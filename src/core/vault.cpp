#include "vault.hpp"
#include "index.hpp"
#include "journal.hpp"
#include "../telegram/client.hpp"
#include "../chunker/chunker.hpp"
#include "../chunker/fastcdc.hpp"
#include "../chunker/hash.hpp"
#include "../compress/zstd.hpp"
#include "../crypto/aes256gcm.hpp"
#include "../crypto/kdf.hpp"
#include "../models/config.hpp"
#include "../util/format.hpp"
#include "../util/tempfile.hpp"
#include "../util/config.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <array>
#include <chrono>
#include <span>
#include <algorithm>
#include <iostream>
#include <cctype>
#include <ranges>
#include <unordered_map>
#include <mutex>

namespace tv {

// ── Implementation ────────────────────────────────────────────────────
class TeleVault::Impl {
public:
    ITelegramTransport& tg;
    std::unique_ptr<IndexManager> index_mgr;
    int64_t channel_id_{};
    bool low_resource_{};

    // Encryption
    std::array<uint8_t, 32> master_key{};
    bool have_key{};

    mutable std::unordered_map<int64_t, FileMetadata> metadata_cache_;
    mutable std::mutex cache_mutex_;
    mutable std::chrono::steady_clock::time_point last_sync_time_{};
    mutable std::mutex sync_mutex_;

    bool sync_with_channel(bool force = false) const {
        std::lock_guard lock(sync_mutex_);
        auto now = std::chrono::steady_clock::now();
        if (!force && std::chrono::duration_cast<std::chrono::seconds>(now - last_sync_time_).count() < 3) {
            return true;
        }
        last_sync_time_ = now;
        if (!index_mgr) return false;

        bool updated = index_mgr->sync(channel_id_);
        if (updated) {
            std::lock_guard clock(cache_mutex_);
            metadata_cache_.clear();
            spdlog::info("Synchronized with channel: {} total files in index", index_mgr->index().files.size());
        }
        return true;
    }

    explicit Impl(ITelegramTransport& tg_client) : tg(tg_client) {}

    std::vector<int64_t> shard_channel_ids_;
    void set_shards(std::vector<int64_t> ids) {
        shard_channel_ids_ = std::move(ids);
    }

    bool initialize(int64_t channel_id, bool low_resource) {
        channel_id_ = channel_id;
        low_resource_ = low_resource;
        tg.set_channel(channel_id);

        index_mgr = std::make_unique<IndexManager>(tg);
        return index_mgr->load(channel_id);
    }

    // ── Key derivation ──────────────────────────────────────────────
    void derive_master_key(const std::string& password) {
        std::string salt_str = "televault" + std::to_string(channel_id_);
        std::span<const uint8_t> salt(
            reinterpret_cast<const uint8_t*>(salt_str.data()), salt_str.size());
        auto key = derive_key(password, salt);
        master_key = key;
        have_key = true;
    }

    // ── Upload pipeline (Streaming chunking with bounded RAM) ──────
    bool push(const std::string& local_path, const VaultOptions& opts, ProgressCallback cb) {
        if (!std::filesystem::exists(local_path)) {
            spdlog::error("File does not exist: {}", local_path);
            return false;
        }

        uint64_t file_size = std::filesystem::file_size(local_path);
        std::string file_name = std::filesystem::path(local_path).filename().string();
        sync_with_channel(true);

        if (opts.encrypted && opts.password.empty()) {
            spdlog::error("Password required for encryption");
            return false;
        }

        if (cb) cb({0, file_size, "Hashing file...", 0});
        auto file_hash = hash_file(local_path);

        // F-8: chunk size resolves from Config through the single
        // resolution point (was a hardcoded 32/256 MB pair that no
        // config value could reach). The low_resource_ member still
        // drives its other behaviours; unifying the flag itself with
        // cfg.low_resource.enabled is a flagged follow-up, not this PR.
        auto chunk_size = effective_chunk_size(ConfigManager::instance().get());

        if (!opts.channel_ids.empty()) {
            shard_channel_ids_ = opts.channel_ids;
        }

        std::unordered_map<std::string, ChunkInfo> delta_chunks;
        int32_t current_version = 1;
        if (opts.delta) {
            auto old_meta = find_metadata(file_name);
            if (old_meta) {
                current_version = old_meta->version + 1;
                for (const auto& c : old_meta->chunks) {
                    if (!c.original_hash.empty()) {
                        delta_chunks[c.original_hash] = c;
                    }
                }
                spdlog::info("Delta sync enabled: found previous version {} with {} chunks",
                             old_meta->version, old_meta->chunks.size());
            }
        }

        // Send initial thread-root metadata message
        FileMetadata meta;
        meta.id = file_hash.substr(0, 16);
        meta.name = file_name;
        meta.size = file_size;
        meta.hash = file_hash;
        meta.encrypted = opts.encrypted;
        // Record the ACTUAL per-file decision: incompressible media (.mp4,
        // .mkv, .zip, ...) bypass compression even when globally enabled.
        // Storing the global flag here marked raw bytes as compressed and
        // broke every read path (pull/cat/stream/preview) with
        // "Invalid or corrupted zstd frame".
        meta.compressed = opts.compressed && should_compress(file_name);
        meta.version = current_version;
        meta.created_at = std::chrono::system_clock::now();
        meta.updated_at = meta.created_at;

        // Check for existing upload journal for crash resumption
        auto journal = UploadJournal::load(file_hash);
        int64_t meta_msg_id = 0;
        if (journal && journal->meta_msg_id() != 0) {
            auto check_msg = tg.get_message(channel_id_, journal->meta_msg_id());
            if (check_msg.id != 0 && !check_msg.text.empty()) {
                meta_msg_id = journal->meta_msg_id();
                spdlog::info("Resuming previous upload for {} (meta_msg_id={})", file_name, meta_msg_id);
            }
        }

        if (meta_msg_id == 0) {
            if (cb) cb({0, file_size, "Initializing metadata...", 0});
            nlohmann::json meta_json = meta;
            meta_msg_id = tg.send_text(channel_id_, meta_json.dump());
            if (meta_msg_id == 0) {
                spdlog::error("Failed to send metadata root message");
                return false;
            }
            journal = UploadJournal(local_path, file_hash, file_size, meta_msg_id);
            journal->save();
        }
        meta.metadata_message_id = meta_msg_id;

        std::ifstream file(local_path, std::ios::binary);
        if (!file && file_size > 0) {
            spdlog::error("Failed to open file for reading: {}", local_path);
            return false;
        }

        // Determine chunk boundaries (FastCDC content-defined if enabled, else fixed-size)
        std::vector<std::pair<uint64_t, uint64_t>> chunk_ranges; // {offset, length}
        if (opts.fastcdc && file_size > (low_resource_ ? 1024 * 1024 : 4 * 1024 * 1024)) {
            FastCDCConfig cdc_cfg = low_resource_
                ? FastCDCConfig::low_resource()
                : FastCDCConfig::default_config();
            FastCDC cdc(cdc_cfg);
            cdc.chunk_file(local_path, [&](const FastCDCChunk& c, std::span<const uint8_t>) {
                chunk_ranges.emplace_back(c.offset, c.length);
                return true;
            });
        }
        if (chunk_ranges.empty()) {
            for (uint64_t offset = 0; offset < file_size || (file_size == 0 && offset == 0); offset += chunk_size) {
                uint64_t len = (file_size > offset) ? std::min(chunk_size, file_size - offset) : 0;
                chunk_ranges.emplace_back(offset, len);
                if (file_size == 0) break;
            }
        }

        uint64_t total_chunks = chunk_ranges.size();
        meta.chunks.reserve(total_chunks);
        uint64_t bytes_processed = 0;
        uint64_t deduplicated_bytes = 0;

        // Structure to hold in-flight chunk upload state for pipelined uploads
        struct PendingUpload {
            ChunkInfo ci;
            std::filesystem::path tmp_path;
            int64_t target_channel;
            uint64_t raw_chunk_size;
            std::future<TelegramClient::FileSendResult> future;
        };
        std::vector<PendingUpload> in_flight_uploads;

        for (uint64_t chunk_idx = 0; chunk_idx < total_chunks; ++chunk_idx) {
            auto [current_offset, this_chunk_size] = chunk_ranges[chunk_idx];

            ChunkInfo ci;
            ci.index = static_cast<int64_t>(chunk_idx);
            ci.offset = current_offset;

            // Check journal reuse for crash resumption
            if (journal && journal->has_chunk(ci.index)) {
                auto saved_chunk = journal->get_chunk(ci.index);
                if (saved_chunk) {
                    ci.message_id = saved_chunk->message_id;
                    ci.file_id = saved_chunk->file_id;
                    ci.size = saved_chunk->size;
                    ci.hash = saved_chunk->hash;
                    ci.original_hash = saved_chunk->original_hash;
                    ci.channel_id = saved_chunk->channel_id;
                    meta.chunks.push_back(std::move(ci));

                    bytes_processed += this_chunk_size;
                    spdlog::info("Resumed chunk {}/{} from journal (msg_id {})",
                                 chunk_idx + 1, total_chunks, saved_chunk->message_id);
                    if (cb) {
                        cb({bytes_processed, file_size,
                            std::format("Resumed chunk {}/{}...", chunk_idx + 1, total_chunks), 0});
                    }
                    continue;
                }
            }

            std::vector<uint8_t> chunk_data(this_chunk_size);
            if (this_chunk_size > 0) {
                file.seekg(current_offset);
                file.read(reinterpret_cast<char*>(chunk_data.data()), this_chunk_size);
                if (!file && !file.eof()) {
                    spdlog::error("Failed to read chunk {} from file", chunk_idx);
                    return false;
                }
            }

            ci.original_hash = hash_data(chunk_data);

            // Check delta sync chunk reuse
            if (opts.delta && this_chunk_size > 0) {
                auto it = delta_chunks.find(ci.original_hash);
                if (it != delta_chunks.end()) {
                    ci.message_id = it->second.message_id;
                    ci.file_id = it->second.file_id;
                    ci.size = it->second.size;
                    ci.hash = it->second.hash;
                    ci.channel_id = it->second.channel_id;
                    if (journal) {
                        journal->record_chunk(ci);
                        journal->save();
                    }
                    meta.chunks.push_back(std::move(ci));

                    bytes_processed += this_chunk_size;
                    deduplicated_bytes += this_chunk_size;
                    spdlog::info("Delta reused chunk {}/{} (msg_id {}, saved {})",
                                 chunk_idx + 1, total_chunks, it->second.message_id, format_size(this_chunk_size));
                    if (cb) {
                        cb({bytes_processed, file_size,
                            std::format("Delta reused chunk {}/{} (saved {})",
                                        chunk_idx + 1, total_chunks, format_size(this_chunk_size)), 0});
                    }
                    continue;
                }
            }

            // Check global chunk deduplication
            if (opts.deduplicate && this_chunk_size > 0) {
                auto existing = find_existing_chunk(ci.original_hash);
                if (existing) {
                    ci.message_id = existing->message_id;
                    ci.file_id = existing->file_id;
                    ci.size = existing->size;
                    ci.hash = existing->hash;
                    ci.channel_id = existing->channel_id;
                    if (journal) {
                        journal->record_chunk(ci);
                        journal->save();
                    }
                    meta.chunks.push_back(std::move(ci));

                    bytes_processed += this_chunk_size;
                    deduplicated_bytes += this_chunk_size;
                    spdlog::info("Deduplicated chunk {}/{} (reused msg_id {}, saved {})",
                                 chunk_idx + 1, total_chunks, existing->message_id, format_size(this_chunk_size));
                    if (cb) {
                        cb({bytes_processed, file_size,
                            std::format("Deduplicated chunk {}/{} (saved {})",
                                        chunk_idx + 1, total_chunks, format_size(this_chunk_size)), 0});
                    }
                    continue;
                }
            }

            if (opts.compressed && should_compress(file_name)) {
                chunk_data = compress_data(chunk_data);
            }
            if (opts.encrypted) {
                chunk_data = encrypt_chunk(chunk_data, opts.password);
            }

            ci.size = chunk_data.size();
            ci.hash = hash_data(chunk_data);

            // Write chunk to temp file for TDLib upload (F-7: safe temp —
            // CSPRNG name, O_EXCL, 0600; was a predictable default-seed rand name)
            std::filesystem::path tmp;
            {
                auto t = create_unique_temp(std::filesystem::temp_directory_path(),
                                            std::format("tv_{}_{}_", meta.id, chunk_idx));
                if (!t) {
                    spdlog::error("Failed to create temp chunk file");
                    return false;
                }
                tmp = t->path;
                if (!t->stream.write(reinterpret_cast<const char*>(chunk_data.data()),
                                     static_cast<std::streamsize>(chunk_data.size()))) {
                    spdlog::error("Failed to write temp chunk file: {}", tmp.string());
                    std::filesystem::remove(tmp);
                    return false;
                }
            }

            // Immediately free chunk data from RAM
            chunk_data.clear();
            chunk_data.shrink_to_fit();

            int64_t target_channel = channel_id_;
            if (!shard_channel_ids_.empty()) {
                target_channel = shard_channel_ids_[chunk_idx % shard_channel_ids_.size()];
            }

            auto launch_upload = [&](ChunkInfo chunk_info, std::filesystem::path path, int64_t channel, uint64_t raw_len) {
                auto fut = tg.send_file_with_id_async(channel, path.string(), meta_msg_id);
                in_flight_uploads.push_back({std::move(chunk_info), std::move(path), channel, raw_len, std::move(fut)});
            };

            launch_upload(std::move(ci), tmp, target_channel, this_chunk_size);

            if (cb) {
                cb({bytes_processed, file_size,
                    std::format("Uploading chunk {}/{} (pipelined)...", chunk_idx + 1, total_chunks), 0});
            }

            // Windowed concurrency: maintain up to 4 uploads in-flight simultaneously
            constexpr size_t kMaxConcurrentUploads = 4;
            while (in_flight_uploads.size() >= kMaxConcurrentUploads || (chunk_idx + 1 == total_chunks && !in_flight_uploads.empty())) {
                auto& cur = in_flight_uploads.front();
                auto send_result = cur.future.get();
                std::filesystem::remove(cur.tmp_path);

                if (send_result.message_id == 0) {
                    spdlog::error("Failed to upload chunk {}", cur.ci.index);
                    for (auto& remaining : in_flight_uploads) {
                        try { remaining.future.wait_for(std::chrono::seconds(1)); } catch (...) {}
                        std::filesystem::remove(remaining.tmp_path);
                    }
                    in_flight_uploads.clear();
                    return false;
                }

                cur.ci.message_id = send_result.message_id;
                cur.ci.file_id = send_result.file_id;
                cur.ci.channel_id = cur.target_channel;
                if (journal) {
                    journal->record_chunk(cur.ci);
                    journal->save();
                }
                bytes_processed += cur.raw_chunk_size;
                meta.chunks.push_back(std::move(cur.ci));

                if (cb) {
                    cb({bytes_processed, file_size,
                        std::format("Uploaded chunk {}/{}", meta.chunks.size(), total_chunks), 0});
                }

                in_flight_uploads.erase(in_flight_uploads.begin());
            }
        }

        meta.total_chunks = meta.chunks.size();

        // Check whether chunk list exceeds Telegram message capacity
        nlohmann::json test_json = meta;
        bool use_manifest_doc = (test_json.dump().size() > 2500 || meta.chunks.size() > 15);

        if (use_manifest_doc) {
            spdlog::info("Generating compressed document manifest for {} chunks to guarantee deliverability",
                         meta.chunks.size());

            nlohmann::json manifest_j = meta.chunks;
            std::string manifest_str = manifest_j.dump();
            std::vector<uint8_t> manifest_data(manifest_str.begin(), manifest_str.end());
            manifest_data = compress_data(manifest_data);
            if (opts.encrypted) {
                manifest_data = encrypt_chunk(manifest_data, opts.password);
            }

            std::filesystem::path manifest_tmp;
            {
                auto t = create_unique_temp(std::filesystem::temp_directory_path(),
                                            std::format("tv_manifest_{}_", meta.id), ".zst");
                if (!t) {
                    spdlog::error("Failed to create temp manifest file");
                    return false;
                }
                manifest_tmp = t->path;
                if (!t->stream.write(reinterpret_cast<const char*>(manifest_data.data()),
                                     static_cast<std::streamsize>(manifest_data.size()))) {
                    spdlog::error("Failed to write temp manifest file: {}", manifest_tmp.string());
                    std::filesystem::remove(manifest_tmp);
                    return false;
                }
            }

            auto msend = tg.send_file_with_id(channel_id_, manifest_tmp.string(), meta_msg_id);
            std::filesystem::remove(manifest_tmp);

            if (msend.message_id == 0) {
                spdlog::error("Failed to upload chunk manifest document");
                return false;
            }

            // Save full metadata copy for in-memory cache
            FileMetadata full_meta = meta;

            // Strip inline chunks from message text to stay well under 4096 characters
            meta.has_manifest = true;
            meta.manifest_message_id = msend.message_id;
            meta.chunks.clear();

            nlohmann::json updated_json = meta;
            if (!tg.edit_message(channel_id_, meta_msg_id, updated_json.dump())) {
                spdlog::error("Failed to update metadata message with manifest pointer");
                return false;
            }

            {
                std::lock_guard lock(cache_mutex_);
                metadata_cache_[meta_msg_id] = std::move(full_meta);
            }
        } else {
            // Update metadata message with inline chunk list
            nlohmann::json updated_json = meta;
            if (!tg.edit_message(channel_id_, meta_msg_id, updated_json.dump())) {
                spdlog::error("Failed to update metadata message with chunk list");
                return false;
            }

            {
                std::lock_guard lock(cache_mutex_);
                metadata_cache_[meta_msg_id] = meta;
            }
        }

        // Save index
        index_mgr->add_file(meta.id, meta_msg_id);
        if (!index_mgr->save(channel_id_)) {
            spdlog::error("Failed to save index");
            return false;
        }

        if (journal) {
            journal->remove();
        }

        if (deduplicated_bytes > 0) {
            spdlog::info("Global deduplication saved {} ({:.1f}%) for {}",
                         format_size(deduplicated_bytes),
                         file_size > 0 ? (100.0 * deduplicated_bytes / file_size) : 0.0,
                         file_name);
        }

        if (cb) cb({file_size, file_size, "Complete", 0});
        spdlog::info("Uploaded {} ({} chunks, {})", file_name, meta.chunks.size(), format_size(file_size));
        return true;
    }

    // ── Download pipeline (Atomic write with temporary swap) ────────
    bool pull(const std::string& vault_path, const std::string& output_path,
              const VaultOptions& opts, ProgressCallback cb)
    {
        auto meta = find_metadata(vault_path);
        if (!meta) {
            spdlog::error("File not found: {}", vault_path);
            return false;
        }

        if (meta->has_manifest && meta->chunks.empty()) {
            if (!resolve_manifest(*meta, opts.password)) {
                spdlog::error("Failed to resolve chunk manifest for: {}", vault_path);
                return false;
            }
        }

        if (meta->encrypted && opts.password.empty()) {
            spdlog::error("Password required for decryption");
            return false;
        }

        auto output = output_path.empty() ? vault_path : output_path;
        // F-7: the pull temp is created safely (O_EXCL, 0600) in the
        // destination directory; the flow below then follows the existing
        // open-at-offset pattern on a file we created ourselves.
        std::string temp_output;
        {
            auto t = create_unique_temp_sibling(output, ".tvt_tmp.");
            if (!t) {
                spdlog::error("Failed to create temp output file next to: {}", output);
                return false;
            }
            temp_output = t->path.string();
        }

        if (cb) cb({0, meta->size, "Downloading...", 0});

        // Pre-allocate temporary output file
        if (meta->size > 0) {
            std::ofstream f(temp_output, std::ios::binary);
            f.seekp(meta->size - 1);
            f.put(0);
            if (!f) {
                spdlog::error("Failed to pre-allocate output file: {}", temp_output);
                std::filesystem::remove(temp_output);
                return false;
            }
        }

        std::string salt_str = "televault" + std::to_string(channel_id_);
        std::span<const uint8_t> fallback_salt(
            reinterpret_cast<const uint8_t*>(salt_str.data()), salt_str.size());

        uint64_t total = 0;
        size_t total_chunks = meta->chunks.size();

        // Pipelined download: prefetch upcoming chunks asynchronously
        struct InFlightDownload {
            size_t chunk_idx;
            int64_t chunk_channel;
            int64_t chunk_mid;
            std::future<bool> future;
        };

        std::vector<InFlightDownload> in_flight_downloads;
        constexpr size_t kMaxConcurrentDownloads = 4;
        size_t next_prefetch_idx = 0;

        auto prefetch_next = [&]() {
            while (in_flight_downloads.size() < kMaxConcurrentDownloads && next_prefetch_idx < total_chunks) {
                const auto& ci = meta->chunks[next_prefetch_idx];
                int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
                int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
                auto fut = tg.download_file_by_message_async(chunk_channel, chunk_mid);
                in_flight_downloads.push_back({next_prefetch_idx, chunk_channel, chunk_mid, std::move(fut)});
                next_prefetch_idx++;
            }
        };

        prefetch_next();

        for (size_t chunk_idx = 0; chunk_idx < total_chunks; ++chunk_idx) {
            const auto& ci = meta->chunks[chunk_idx];
            if (cb) {
                cb({total, meta->size,
                    std::format("Chunk {}/{}...", ci.index + 1, meta->chunks.size()), 0});
            }

            // Ensure our target chunk is in-flight and wait for it
            if (in_flight_downloads.empty() || in_flight_downloads.front().chunk_idx != chunk_idx) {
                int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
                int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
                auto fut = tg.download_file_by_message_async(chunk_channel, chunk_mid);
                in_flight_downloads.insert(in_flight_downloads.begin(), {chunk_idx, chunk_channel, chunk_mid, std::move(fut)});
            }

            auto cur = std::move(in_flight_downloads.front());
            in_flight_downloads.erase(in_flight_downloads.begin());

            if (!cur.future.get()) {
                spdlog::error("Failed to download chunk {}", ci.index);
                std::filesystem::remove(temp_output);
                return false;
            }

            // Keep pipeline filled
            prefetch_next();

            auto msg = tg.get_message(cur.chunk_channel, cur.chunk_mid);
            auto finfo = tg.get_file_info(msg.file_id);
            if (!finfo || finfo->local_path.empty()) {
                spdlog::error("Cannot locate downloaded file for chunk {}", ci.index);
                std::filesystem::remove(temp_output);
                return false;
            }

            std::ifstream f(finfo->local_path, std::ios::binary | std::ios::ate);
            auto fsize = f.tellg();
            f.seekg(0);
            std::vector<uint8_t> data(fsize);
            f.read(reinterpret_cast<char*>(data.data()), fsize);
            f.close();

            // Verify cipher hash
            if (hash_data(data) != ci.hash) {
                spdlog::error("Cipher hash mismatch on chunk {}", ci.index);
                std::filesystem::remove(temp_output);
                return false;
            }

            // Decrypt
            if (meta->encrypted) {
                try {
                    data = decrypt_chunk(data, opts.password, fallback_salt);
                } catch (const std::exception& e) {
                    spdlog::error("Decryption failed on chunk {}: {}", ci.index, e.what());
                    std::filesystem::remove(temp_output);
                    return false;
                }
            }

            // Decompress (tolerant: legacy mis-flagged raw chunks pass through)
            if (meta->compressed) {
                try {
                    data = decompress_data_tolerant(data, true);
                } catch (const std::exception& e) {
                    spdlog::error("Decompression failed on chunk {}: {}", ci.index, e.what());
                    std::filesystem::remove(temp_output);
                    return false;
                }
            }

            // Verify original hash
            if (!ci.original_hash.empty() && hash_data(data) != ci.original_hash) {
                spdlog::error("Original hash mismatch on chunk {}", ci.index);
                std::filesystem::remove(temp_output);
                return false;
            }

            // Write chunk at offset in temporary file
            {
                std::ofstream out(temp_output, std::ios::binary | std::ios::in | std::ios::out);
                out.seekp(ci.offset);
                out.write(reinterpret_cast<const char*>(data.data()), data.size());
            }
            total += data.size();

            if (cb) {
                cb({total, meta->size,
                    std::format("Downloaded chunk {}/{}", ci.index + 1, meta->chunks.size()),
                    static_cast<double>(total) / std::chrono::duration<double>(
                        std::chrono::steady_clock::now().time_since_epoch()).count()});
            }
        }

        // Verify full file hash before finalizing
        if (meta->size > 0) {
            auto final_hash = hash_file(temp_output);
            if (final_hash != meta->hash) {
                spdlog::error("File hash mismatch — download may be corrupted: computed {} != expected {}",
                              final_hash, meta->hash);
                std::filesystem::remove(temp_output);
                return false;
            }
        }

        // Atomically replace target destination
        std::error_code ec;
        std::filesystem::rename(temp_output, output, ec);
        if (ec) {
            std::filesystem::copy_file(temp_output, output, std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::remove(temp_output);
            if (ec) {
                spdlog::error("Failed to commit downloaded file: {}", ec.message());
                return false;
            }
        }

        if (cb) cb({meta->size, meta->size, "Complete", 0});
        spdlog::info("Downloaded {} (verified)", output);
        return true;
    }

    bool cat(const std::string& vault_path, const VaultOptions& opts, ProgressCallback cb) {
        auto meta = find_metadata(vault_path);
        if (!meta) return false;

        if (meta->has_manifest && meta->chunks.empty()) {
            if (!resolve_manifest(*meta, opts.password)) {
                spdlog::error("Failed to resolve chunk manifest for: {}", vault_path);
                return false;
            }
        }

        if (meta->encrypted && opts.password.empty()) {
            spdlog::error("File is encrypted — password required for cat");
            return false;
        }

        std::string salt_str = "televault" + std::to_string(channel_id_);
        std::span<const uint8_t> fallback_salt(
            reinterpret_cast<const uint8_t*>(salt_str.data()), salt_str.size());

        for (auto& ci : meta->chunks) {
            int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
            int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
            if (!tg.download_file_by_message(chunk_channel, chunk_mid)) break;

            auto msg = tg.get_message(chunk_channel, chunk_mid);
            auto finfo = tg.get_file_info(msg.file_id);
            if (!finfo || finfo->local_path.empty()) break;

            std::ifstream f(finfo->local_path, std::ios::binary);
            if (!f) break;

            std::vector<uint8_t> file_data((std::istreambuf_iterator<char>(f)),
                                            std::istreambuf_iterator<char>());

            auto data = std::move(file_data);
            if (meta->encrypted) {
                try {
                    data = decrypt_chunk(data, opts.password, fallback_salt);
                } catch (const std::exception& e) {
                    spdlog::error("Decryption failed for chunk {}: {}", ci.index, e.what());
                    return false;
                }
            }

            if (meta->compressed) {
                try {
                    data = decompress_data_tolerant(data, true);
                } catch (const std::exception& e) {
                    spdlog::error("Decompression failed for chunk {}: {}", ci.index, e.what());
                    return false;
                }
            }
            std::cout.write(reinterpret_cast<const char*>(data.data()), data.size());
            if (!std::cout) {
                spdlog::error("Write to stdout failed");
                return false;
            }
        }
        return true;
    }

    std::optional<std::vector<uint8_t>> read_first_chunk(const std::string& vault_path, const VaultOptions& opts) {
        auto meta = find_metadata(vault_path);
        if (!meta) return std::nullopt;

        if (meta->has_manifest && meta->chunks.empty()) {
            if (!resolve_manifest(*meta, opts.password)) {
                return std::nullopt;
            }
        }

        if (meta->chunks.empty()) return std::nullopt;

        if (meta->encrypted && opts.password.empty()) {
            spdlog::error("File is encrypted — password required");
            return std::nullopt;
        }

        std::string salt_str = "televault" + std::to_string(channel_id_);
        std::span<const uint8_t> fallback_salt(
            reinterpret_cast<const uint8_t*>(salt_str.data()), salt_str.size());

        auto& ci = meta->chunks[0];
        int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
        int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
        if (!tg.download_file_by_message(chunk_channel, chunk_mid)) return std::nullopt;

        auto msg = tg.get_message(chunk_channel, chunk_mid);
        auto finfo = tg.get_file_info(msg.file_id);
        if (!finfo || finfo->local_path.empty()) return std::nullopt;

        std::ifstream f(finfo->local_path, std::ios::binary);
        if (!f) return std::nullopt;

        std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)),
                                  std::istreambuf_iterator<char>());

        if (meta->encrypted) {
            try {
                data = decrypt_chunk(data, opts.password, fallback_salt);
            } catch (const std::exception& e) {
                spdlog::error("Decryption failed for chunk 0: {}", e.what());
                return std::nullopt;
            }
        }

        if (meta->compressed) {
            try {
                data = decompress_data_tolerant(data, true);
            } catch (const std::exception& e) {
                spdlog::error("Decompression failed for chunk 0: {}", e.what());
                return std::nullopt;
            }
        }

        return data;
    }

    // ── Disaster Recovery (Rebuild index from channel messages) ──────
    bool recover_index() {
        spdlog::info("Starting index recovery from channel history...");
        int64_t current_from = 0;
        int recovered = 0;

        while (true) {
            auto history = tg.get_chat_history(channel_id_, current_from, 100);
            if (history.empty()) break;
            int64_t last_id = current_from;

            for (const auto& msg : history) {
                last_id = msg.id;
                if (msg.text.empty()) continue;
                try {
                    auto j = nlohmann::json::parse(msg.text);
                    if (j.contains("id") && j.contains("name") && (j.contains("chunks") || j.contains("has_manifest"))) {
                        auto meta = j.get<FileMetadata>();
                        index_mgr->add_file(meta.id, msg.id);
                        recovered++;
                        spdlog::info("Recovered entry: fid={} name={} mid={}", meta.id, meta.name, msg.id);
                    }
                } catch (...) {
                    // Not a valid FileMetadata JSON message, ignore
                }
            }

            if (last_id == current_from || history.size() < 100) break;
            current_from = last_id;
        }

        if (recovered > 0) {
            index_mgr->save(channel_id_);
            spdlog::info("Recovery complete: {} files found and index updated", recovered);
            return true;
        }
        spdlog::warn("No file metadata found to recover");
        return false;
    }

    // ── Filesystem operations ───────────────────────────────────────
    std::vector<FileEntry> list_files() const {
        sync_with_channel();
        std::vector<FileEntry> entries;
        bool index_updated = false;
        spdlog::debug("list_files: index contains {} files", index_mgr->index().files.size());
        for (auto& [fid, mid] : index_mgr->index().files) {
            spdlog::debug("list_files: entry fid={} mid={}", fid, mid);
            auto meta = get_metadata(mid);
            if (!meta) {
                spdlog::warn("list_files: get_metadata failed for fid={} mid={}", fid, mid);
                continue;
            }
            if (meta->is_trashed) continue; // Skip trashed files

            if (meta->metadata_message_id != 0 && meta->metadata_message_id != mid) {
                const_cast<IndexManager&>(*index_mgr).add_file(fid, meta->metadata_message_id);
                index_updated = true;
            }
            entries.push_back(make_entry(*meta));
        }
        if (index_updated) {
            const_cast<IndexManager&>(*index_mgr).save(channel_id_);
            spdlog::info("list_files: auto-healed index saved to Telegram");
        }
        return entries;
    }

    std::vector<FileEntry> list_trash() const {
        sync_with_channel();
        std::vector<FileEntry> entries;
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (!meta || !meta->is_trashed) continue;
            entries.push_back(make_entry(*meta));
        }
        return entries;
    }

    std::vector<FileEntry> find_files(const std::string& query) const {
        sync_with_channel();
        std::vector<FileEntry> results;
        auto lq = query;
        std::ranges::transform(lq, lq.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });

        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (!meta || meta->is_trashed) continue;
            auto ln = meta->name;
            std::ranges::transform(ln, ln.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });
            if (ln.find(lq) != std::string::npos || meta->id.find(lq) != std::string::npos) {
                results.push_back(make_entry(*meta));
            }
        }
        return results;
    }

    std::optional<FileMetadata> get_file_info(const std::string& path) const {
        return find_metadata(path);
    }

    bool delete_file(const std::string& path, bool purge = false) {
        sync_with_channel(true);
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (!meta) continue;
            if (meta->name != path && meta->id != path && fid != path &&
                !(path.size() >= 6 && meta->id.starts_with(path))) {
                continue;
            }

            int64_t target_mid = meta->metadata_message_id != 0 ? meta->metadata_message_id : mid;

            if (!purge && !meta->is_trashed) {
                // Soft delete: flag as trashed
                meta->is_trashed = true;
                meta->trashed_at = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                nlohmann::json j = *meta;
                tg.edit_message(channel_id_, target_mid, j.dump());
                spdlog::info("Moved file {} to encrypted trash", meta->name);
                return true;
            }

            // Permanent purge
            std::vector<int64_t> ids{target_mid};
            for (auto& ci : meta->chunks) {
                int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
                int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
                if (chunk_mid != 0 && chunk_mid != target_mid) {
                    if (chunk_channel == channel_id_) {
                        ids.push_back(chunk_mid);
                    } else {
                        tg.delete_messages(chunk_channel, {chunk_mid});
                    }
                }
            }
            tg.delete_messages(channel_id_, ids);
            index_mgr->remove_file(fid);
            index_mgr->save(channel_id_);
            spdlog::info("Permanently purged file {}", meta->name);
            return true;
        }
        return false;
    }

    bool restore_file(const std::string& path) {
        sync_with_channel(true);
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (!meta) continue;
            if (meta->name != path && meta->id != path && fid != path &&
                !(path.size() >= 6 && meta->id.starts_with(path))) {
                continue;
            }
            if (!meta->is_trashed) {
                spdlog::warn("File {} is not in trash", meta->name);
                return false;
            }

            int64_t target_mid = meta->metadata_message_id != 0 ? meta->metadata_message_id : mid;
            meta->is_trashed = false;
            meta->trashed_at = 0;
            nlohmann::json j = *meta;
            tg.edit_message(channel_id_, target_mid, j.dump());
            spdlog::info("Restored file {} from trash", meta->name);
            return true;
        }
        return false;
    }

    bool empty_trash() {
        sync_with_channel(true);
        std::vector<std::string> to_remove;
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (!meta || !meta->is_trashed) continue;

            int64_t target_mid = meta->metadata_message_id != 0 ? meta->metadata_message_id : mid;
            std::vector<int64_t> ids{target_mid};
            for (auto& ci : meta->chunks) {
                int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
                int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
                if (chunk_mid != 0 && chunk_mid != target_mid) {
                    if (chunk_channel == channel_id_) {
                        ids.push_back(chunk_mid);
                    } else {
                        tg.delete_messages(chunk_channel, {chunk_mid});
                    }
                }
            }
            tg.delete_messages(channel_id_, ids);
            to_remove.push_back(fid);
        }
        for (const auto& fid : to_remove) {
            index_mgr->remove_file(fid);
        }
        if (!to_remove.empty()) {
            index_mgr->save(channel_id_);
        }
        spdlog::info("Emptied trash: {} files permanently deleted", to_remove.size());
        return true;
    }

    bool verify_file(const std::string& path) {
        auto meta = find_metadata(path);
        if (!meta) return false;

        // Manifest-backed files keep chunks out-of-line; the manifest
        // document itself must exist for the file to be recoverable.
        if (meta->has_manifest) {
            if (meta->manifest_message_id == 0) {
                spdlog::error("File {} has manifest flag but no manifest message id", path);
                return false;
            }
            auto mmsg = tg.get_message(channel_id_, meta->manifest_message_id);
            if (mmsg.id == 0) {
                spdlog::error("Manifest document message not found for {}", path);
                return false;
            }
            if (!meta->chunks.empty()) {
                spdlog::warn("File {} has both manifest and inline chunks; checking both", path);
            } else {
                return true;
            }
        }

        for (auto& ci : meta->chunks) {
            int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
            auto msg = tg.get_message(channel_id_, chunk_mid);
            if (msg.id == 0) {
                spdlog::error("Chunk {} message not found", ci.index);
                return false;
            }
        }
        return true;
    }

    // ── Index introspection & maintenance (gc support) ──────────────
    std::vector<std::pair<std::string, int64_t>> index_entries() const {
        std::vector<std::pair<std::string, int64_t>> out;
        for (auto& [fid, mid] : index_mgr->index().files) {
            out.emplace_back(fid, mid);
        }
        return out;
    }

    std::optional<FileMetadata> get_metadata_by_id(int64_t metadata_msg_id) const {
        return get_metadata(metadata_msg_id);
    }

    bool remove_index_entry(const std::string& file_id) {
        index_mgr->remove_file(file_id);
        return index_mgr->save(channel_id_);
    }

    bool save_index() {
        return index_mgr->save(channel_id_);
    }

    // ── Helpers ─────────────────────────────────────────────────────
    bool resolve_manifest(FileMetadata& meta, const std::string& password) const {
        if (!meta.has_manifest || meta.manifest_message_id == 0) return true;
        if (!meta.chunks.empty()) return true;

        spdlog::debug("Resolving manifest document msg_id={} for file {}", meta.manifest_message_id, meta.name);
        if (!tg.download_file_by_message(channel_id_, meta.manifest_message_id)) {
            spdlog::error("Failed to download manifest document for {}", meta.name);
            return false;
        }

        auto msg = tg.get_message(channel_id_, meta.manifest_message_id);
        auto finfo = tg.get_file_info(msg.file_id);
        if (!finfo || finfo->local_path.empty()) {
            spdlog::error("Cannot locate manifest file on disk for {}", meta.name);
            return false;
        }

        std::ifstream f(finfo->local_path, std::ios::binary | std::ios::ate);
        if (!f) return false;
        auto fsize = f.tellg();
        f.seekg(0);
        std::vector<uint8_t> data(fsize);
        f.read(reinterpret_cast<char*>(data.data()), fsize);
        f.close();

        if (meta.encrypted) {
            std::string salt_str = "televault" + std::to_string(channel_id_);
            std::span<const uint8_t> fallback_salt(
                reinterpret_cast<const uint8_t*>(salt_str.data()), salt_str.size());
            try {
                if (password.empty() && have_key) {
                    data = decrypt_chunk(data, std::span<const uint8_t>(master_key));
                } else {
                    data = decrypt_chunk(data, password, fallback_salt);
                }
            } catch (const std::exception& e) {
                spdlog::error("Failed to decrypt manifest document: {}", e.what());
                return false;
            }
        }

        try {
            data = decompress_data(data);
        } catch (const std::exception& e) {
            spdlog::error("Failed to decompress manifest document: {}", e.what());
            return false;
        }

        std::string manifest_str(data.begin(), data.end());
        try {
            auto j = nlohmann::json::parse(manifest_str);
            if (j.is_array()) {
                meta.chunks = j.get<std::vector<ChunkInfo>>();
            } else if (j.contains("chunks") && j["chunks"].is_array()) {
                meta.chunks = j["chunks"].get<std::vector<ChunkInfo>>();
            }
            {
                std::lock_guard lock(cache_mutex_);
                metadata_cache_[meta.metadata_message_id] = meta;
            }
            return true;
        } catch (const std::exception& e) {
            spdlog::error("Failed to parse manifest JSON: {}", e.what());
            return false;
        }
    }

    std::optional<FileMetadata> get_metadata(int64_t msg_id) const {
        {
            std::lock_guard lock(cache_mutex_);
            if (auto it = metadata_cache_.find(msg_id); it != metadata_cache_.end()) {
                return it->second;
            }
        }

        auto try_parse = [this](int64_t id) -> std::optional<FileMetadata> {
            auto msg = tg.get_message(channel_id_, id);
            if (msg.text.empty()) return std::nullopt;
            try {
                auto j = nlohmann::json::parse(msg.text);
                auto meta = j.get<FileMetadata>();
                meta.metadata_message_id = id;
                return meta;
            } catch (const std::exception& e) {
                return std::nullopt;
            }
        };

        auto meta = try_parse(msg_id);
        if (meta) {
            std::lock_guard lock(cache_mutex_);
            metadata_cache_[msg_id] = *meta;
            return meta;
        }

        // Self-healing: if msg_id was off (e.g. pinned notification or temp id offset), check nearby IDs
        int64_t seq = msg_id >> 20;
        for (int64_t offset : {1, -1, 2, -2, 3, -3}) {
            int64_t adj_id = (seq + offset) << 20;
            auto adj_meta = try_parse(adj_id);
            if (adj_meta) {
                spdlog::info("get_metadata: self-healed msg_id {} -> {}", msg_id, adj_id);
                std::lock_guard lock(cache_mutex_);
                metadata_cache_[msg_id] = *adj_meta;
                metadata_cache_[adj_id] = *adj_meta;
                return adj_meta;
            }
        }
        return std::nullopt;
    }

    std::optional<ChunkInfo> find_existing_chunk(const std::string& original_hash) const {
        if (original_hash.empty()) return std::nullopt;
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (meta) {
                if (meta->has_manifest && meta->chunks.empty()) {
                    resolve_manifest(*meta, "");
                }
                for (const auto& c : meta->chunks) {
                    if (!c.original_hash.empty() && c.original_hash == original_hash && c.message_id != 0) {
                        return c;
                    }
                }
            }
        }
        return std::nullopt;
    }

    static std::string to_lower(std::string_view s) {
        std::string res(s);
        std::transform(res.begin(), res.end(), res.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return res;
    }

    std::vector<FileMetadata> find_all_matching(const std::string& query) const {
        sync_with_channel();
        std::vector<FileMetadata> matches;
        std::string q_lower = to_lower(query);

        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (!meta || meta->is_trashed) continue;

            if (query.empty() || meta->name == query || meta->id == query || fid == query) {
                matches.push_back(*meta);
                continue;
            }
            if (meta->id.starts_with(query)) {
                matches.push_back(*meta);
                continue;
            }
            std::string name_lower = to_lower(meta->name);
            if (name_lower.find(q_lower) != std::string::npos) {
                matches.push_back(*meta);
            }
        }
        return matches;
    }

    std::optional<FileMetadata> find_metadata(const std::string& path) const {
        sync_with_channel();
        // Pass 1: exact matches
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (meta && !meta->is_trashed) {
                if (meta->name == path || meta->id == path || fid == path) {
                    return meta;
                }
            }
        }
        // Pass 2: ID prefix or exact case-insensitive name match
        std::string path_lower = to_lower(path);
        for (auto& [fid, mid] : index_mgr->index().files) {
            auto meta = get_metadata(mid);
            if (meta && !meta->is_trashed) {
                if ((path.size() >= 4 && meta->id.starts_with(path)) ||
                    to_lower(meta->name) == path_lower) {
                    return meta;
                }
            }
        }
        // Pass 3: substring match
        auto matches = find_all_matching(path);
        if (matches.size() == 1) {
            return matches[0];
        }
        return std::nullopt;
    }

    std::optional<std::vector<uint8_t>> read_byte_range(
        const std::string& vault_path, uint64_t start_byte, uint64_t end_byte,
        const VaultOptions& opts)
    {
        auto meta = find_metadata(vault_path);
        if (!meta) return std::nullopt;

        if (meta->has_manifest && meta->chunks.empty()) {
            std::string pw = opts.password;
            if (!resolve_manifest(*meta, pw)) {
                return std::nullopt;
            }
        }

        if (meta->chunks.empty()) return std::nullopt;

        if (start_byte >= meta->size) return std::vector<uint8_t>{};
        end_byte = std::min(end_byte, meta->size > 0 ? meta->size - 1 : 0);
        if (start_byte > end_byte) return std::vector<uint8_t>{};

        std::vector<uint8_t> result;
        result.reserve(end_byte - start_byte + 1);

        std::string salt_str = "televault" + std::to_string(channel_id_);
        std::span<const uint8_t> fallback_salt(
            reinterpret_cast<const uint8_t*>(salt_str.data()), salt_str.size());

        for (const auto& ci : meta->chunks) {
            uint64_t chunk_start = ci.offset;
            if (chunk_start > end_byte) break;

            int64_t chunk_channel = (ci.channel_id != 0) ? ci.channel_id : channel_id_;
            int64_t chunk_mid = (ci.message_id != 0) ? ci.message_id : meta->metadata_message_id;
            if (!tg.download_file_by_message(chunk_channel, chunk_mid)) continue;
            auto msg = tg.get_message(chunk_channel, chunk_mid);
            auto finfo = tg.get_file_info(msg.file_id);
            if (!finfo || finfo->local_path.empty()) continue;

            std::ifstream f(finfo->local_path, std::ios::binary);
            if (!f) continue;
            std::vector<uint8_t> cdata((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

            try {
                if (meta->encrypted) {
                    std::string pw = opts.password;
                    if (pw.empty() && have_key) {
                        cdata = decrypt_chunk(cdata, std::span<const uint8_t>(master_key));
                    } else {
                        cdata = decrypt_chunk(cdata, pw, fallback_salt);
                    }
                }
                if (meta->compressed) {
                    cdata = decompress_data_tolerant(cdata, true);
                }
            } catch (const std::exception& e) {
                // Never let per-chunk crypto errors escape as uncaught
                // exceptions (they aborted the HTTP stream thread via
                // std::terminate). Log once and signal failure so the
                // server returns HTTP 500 instead of core-dumping.
                spdlog::error("Chunk {} decode failed (wrong password or corrupted data): {}",
                              ci.index, e.what());
                return std::nullopt;
            }

            uint64_t pt_start = ci.offset;
            uint64_t pt_end = pt_start + cdata.size();
            if (pt_start <= end_byte && pt_end > start_byte) {
                uint64_t slice_start = (start_byte > pt_start) ? (start_byte - pt_start) : 0;
                uint64_t slice_end = std::min(static_cast<uint64_t>(cdata.size()), end_byte - pt_start + 1);
                if (slice_end > slice_start) {
                    result.insert(result.end(), cdata.begin() + slice_start, cdata.begin() + slice_end);
                }
            }
            if (pt_end > end_byte) break;
        }
        return result;
    }

    static FileEntry make_entry(const FileMetadata& meta) {
        FileEntry e;
        e.id = meta.id;
        e.name = meta.name;
        e.size = meta.size;
        e.hash = meta.hash;
        e.encrypted = meta.encrypted;
        e.compressed = meta.compressed;
        e.chunk_count = static_cast<int>(meta.chunks.size());
        e.is_trashed = meta.is_trashed;
        e.version = meta.version;
        e.created_at = meta.created_at;
        return e;
    }
};

// ── Public API ────────────────────────────────────────────────────────
TeleVault::TeleVault(ITelegramTransport& tg) : impl_(std::make_unique<Impl>(tg)) {}
TeleVault::~TeleVault() = default;

bool TeleVault::initialize(int64_t channel_id, bool low_resource) {
    return impl_->initialize(channel_id, low_resource);
}

void TeleVault::set_shards(std::vector<int64_t> shard_channel_ids) {
    impl_->set_shards(std::move(shard_channel_ids));
}

bool TeleVault::push(const std::string& path, const VaultOptions& opts, ProgressCallback cb) {
    return impl_->push(path, opts, std::move(cb));
}

bool TeleVault::pull(const std::string& path, const std::string& output,
                     const VaultOptions& opts, ProgressCallback cb) {
    return impl_->pull(path, output, opts, std::move(cb));
}

bool TeleVault::cat(const std::string& path, const VaultOptions& opts, ProgressCallback cb) {
    return impl_->cat(path, opts, std::move(cb));
}

std::optional<std::vector<uint8_t>> TeleVault::read_first_chunk(const std::string& path, const VaultOptions& opts) {
    return impl_->read_first_chunk(path, opts);
}

std::optional<std::vector<uint8_t>> TeleVault::read_byte_range(
    const std::string& path, uint64_t start_byte, uint64_t end_byte, const VaultOptions& opts) {
    return impl_->read_byte_range(path, start_byte, end_byte, opts);
}

std::vector<std::pair<std::string, int64_t>> TeleVault::index_entries() const {
    return impl_->index_entries();
}

std::optional<FileMetadata> TeleVault::get_metadata_by_id(int64_t metadata_msg_id) const {
    return impl_->get_metadata_by_id(metadata_msg_id);
}

bool TeleVault::remove_index_entry(const std::string& file_id) {
    return impl_->remove_index_entry(file_id);
}

bool TeleVault::save_index() {
    return impl_->save_index();
}

std::vector<FileEntry> TeleVault::list_files() const {
    return impl_->list_files();
}

std::vector<FileEntry> TeleVault::list_trash() const {
    return impl_->list_trash();
}

std::vector<FileEntry> TeleVault::find_files(const std::string& query) const {
    return impl_->find_files(query);
}

std::vector<FileMetadata> TeleVault::find_all_matching(const std::string& query) const {
    return impl_->find_all_matching(query);
}

std::optional<FileMetadata> TeleVault::get_file_info(const std::string& path) const {
    return impl_->get_file_info(path);
}

bool TeleVault::delete_file(const std::string& path, bool purge) {
    return impl_->delete_file(path, purge);
}

bool TeleVault::restore_file(const std::string& path) {
    return impl_->restore_file(path);
}

bool TeleVault::empty_trash() {
    return impl_->empty_trash();
}

bool TeleVault::verify_file(const std::string& path) {
    return impl_->verify_file(path);
}

bool TeleVault::recover_index() {
    return impl_->recover_index();
}

bool TeleVault::sync(bool force) {
    return impl_->sync_with_channel(force);
}

} // namespace tv

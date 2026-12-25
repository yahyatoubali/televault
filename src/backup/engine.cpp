#include "engine.hpp"
#include "incremental.hpp"
#include "../telegram/client.hpp"
#include "../core/vault.hpp"
#include "../chunker/hash.hpp"
#include "../models/retention.hpp"
#include "../util/config.hpp"
#include "../util/format.hpp"
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <filesystem>
#include <chrono>
#include <set>
#include <unordered_map>

namespace tv {

class BackupEngine::Impl {
public:
    TeleVault& vault;
    ITelegramTransport& tg;

    Impl(TeleVault& v, ITelegramTransport& c) : vault(v), tg(c) {}

    int64_t get_channel_id() const {
        return ConfigManager::instance().get().channel_id;
    }

    // ── Snapshot index management ──────────────────────────────────
    SnapshotIndex load_index() const {
        auto chat_id = get_channel_id();
        auto& cfg = ConfigManager::instance().get();
        int64_t msg_id = cfg.snapshot_index_msg_id;

        if (msg_id != 0) {
            auto msg = tg.get_message(chat_id, msg_id);
            if (!msg.text.empty()) {
                try {
                    auto j = nlohmann::json::parse(msg.text);
                    if (j.value("type", "") == "snapshot_index") {
                        return j.get<SnapshotIndex>();
                    }
                } catch (...) {}
            }
        }

        // Search recent history for snapshot_index if not in config
        auto history = tg.get_chat_history(chat_id, 0, 50);
        for (const auto& m : history) {
            if (m.text.empty()) continue;
            try {
                auto j = nlohmann::json::parse(m.text);
                if (j.value("type", "") == "snapshot_index") {
                    auto cfg_copy = ConfigManager::instance().get();
                    cfg_copy.snapshot_index_msg_id = m.id;
                    ConfigManager::instance().set(cfg_copy);
                    ConfigManager::instance().save();
                    return j.get<SnapshotIndex>();
                }
            } catch (...) {}
        }

        return {};
    }

    bool save_index(const SnapshotIndex& idx) {
        auto chat_id = get_channel_id();
        auto json_str = nlohmann::json(idx).dump();
        auto& cfg = ConfigManager::instance().get();
        int64_t msg_id = cfg.snapshot_index_msg_id;

        bool saved = false;
        if (msg_id != 0) {
            saved = tg.edit_message(chat_id, msg_id, json_str);
        }
        if (!saved) {
            auto new_id = tg.send_text(chat_id, json_str);
            if (new_id > 0) {
                auto cfg_copy = ConfigManager::instance().get();
                cfg_copy.snapshot_index_msg_id = new_id;
                ConfigManager::instance().set(cfg_copy);
                ConfigManager::instance().save();
                return true;
            }
            return false;
        }
        return true;
    }

    // ── Snapshot CRUD ──────────────────────────────────────────────
    bool save_snapshot(const Snapshot& snap) {
        auto chat_id = get_channel_id();
        auto json_str = nlohmann::json(snap).dump();
        auto msg_id = tg.send_text(chat_id, json_str);
        if (msg_id == 0) return false;

        auto idx = load_index();
        idx.snapshots[snap.id] = msg_id;
        return save_index(idx);
    }

    std::optional<Snapshot> load_snapshot(int64_t msg_id) const {
        auto chat_id = get_channel_id();
        auto msg = tg.get_message(chat_id, msg_id);
        if (msg.text.empty()) return std::nullopt;
        try {
            return nlohmann::json::parse(msg.text).get<Snapshot>();
        } catch (...) {
            return std::nullopt;
        }
    }

    bool delete_snapshot_msg(const std::string& snapshot_id) {
        auto idx = load_index();
        auto it = idx.snapshots.find(snapshot_id);
        if (it == idx.snapshots.end()) return false;

        tg.delete_messages(get_channel_id(), {it->second});
        idx.snapshots.erase(it);
        return save_index(idx);
    }

    // ── Core operations ────────────────────────────────────────────
    bool create_snapshot(const std::string& name,
                         const std::vector<std::string>& paths,
                         const std::string& password,
                         bool incremental,
                         ProgressCallback cb)
    {
        Snapshot snap;
        snap.id = std::format("{:x}", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
        snap.name = name;
        snap.created_at = std::chrono::system_clock::now();

        size_t total_files = 0;
        for (auto& p : paths) {
            if (std::filesystem::is_directory(p)) {
                for (auto& entry : std::filesystem::recursive_directory_iterator(p)) {
                    if (entry.is_regular_file()) ++total_files;
                }
            } else {
                ++total_files;
            }
        }

        // F-14b: for an incremental snapshot, list the vault ONCE
        // and key it by name. The pre-fix code called list_files()
        // inside the per-file loop (an O(files x sync-queries)
        // blow-up) and treated a name match alone as "unchanged".
        std::unordered_map<std::string, FileEntry> by_name;
        if (incremental) {
            for (auto& f : vault.list_files()) by_name.emplace(f.name, f);
        }

        size_t processed = 0;

        for (auto& base_path : paths) {
            auto process_file = [&](const std::string& file_path, const std::string& rel_path) {
                if (cb) {
                    cb({static_cast<uint64_t>(processed),
                        static_cast<uint64_t>(total_files),
                        std::format("Backing up {}...", std::filesystem::path(file_path).filename().string()),
                        0});
                }

                std::string fname = std::filesystem::path(file_path).filename().string();

                // F-14b: "unchanged" needs evidence — same size AND
                // same Blake3 hash as the vault entry. The local
                // file is hashed only when the sizes already match
                // (a size mismatch is changed by definition). Name
                // collisions: the map holds one vault entry per
                // basename, so a second local file with the same
                // basename but different content hash-compares
                // against that entry, mismatches, and uploads; the
                // snapshot still records each file under its own
                // relative path, so restore stays correct. That is
                // the known limit of name-keyed vault storage.
                const FileEntry* existing = nullptr;
                if (incremental) {
                    auto it = by_name.find(fname);
                    if (it != by_name.end()) existing = &it->second;
                }
                const uint64_t local_size = std::filesystem::file_size(file_path);
                std::string local_hash;
                bool unchanged = false;
                if (existing && existing->size == local_size) {
                    local_hash = hash_file(file_path);
                    unchanged = snapshot_file_unchanged(*existing, local_size, local_hash);
                }

                if (unchanged) {
                    // Proven unchanged — reference the vault entry.
                    spdlog::debug("Skipping unchanged file: {}", file_path);
                } else {
                    // New or changed: upload this version.
                    VaultOptions opts;
                    opts.password = password;
                    if (!vault.push(file_path, opts)) {
                        spdlog::error("Failed to backup: {}", file_path);
                        return;
                    }
                }

                SnapshotFile sf;
                sf.name = fname;
                sf.path = rel_path;
                sf.size = local_size;
                sf.hash = local_hash;
                // The incremental flag marks a true reference: an
                // entry this snapshot did not upload.
                sf.incremental = incremental && unchanged;
                try {
                    auto ftime = std::filesystem::last_write_time(file_path);
                    sf.modified_at = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                        ftime - std::filesystem::file_time_type::clock::now() +
                        std::chrono::system_clock::now());
                } catch (...) {
                    // Leave the default timestamp on error.
                }
                if (unchanged) {
                    sf.file_id = existing->id;
                } else {
                    auto info = vault.get_file_info(fname);
                    if (info) {
                        sf.file_id = info->id;
                        if (sf.hash.empty()) sf.hash = info->hash;
                    }
                }
                snap.files.push_back(std::move(sf));
                ++processed;
            };

            if (std::filesystem::is_directory(base_path)) {
                for (auto& entry : std::filesystem::recursive_directory_iterator(base_path)) {
                    if (entry.is_regular_file()) {
                        std::string rel = std::filesystem::relative(entry.path(), base_path).string();
                        process_file(entry.path().string(), rel);
                    }
                }
            } else {
                std::string rel = std::filesystem::path(base_path).filename().string();
                process_file(base_path, rel);
            }
        }

        uint64_t total_bytes = 0;
        for (const auto& sf : snap.files) {
            total_bytes += sf.size;
        }
        snap.file_count = snap.files.size();
        snap.total_size = total_bytes;
        snap.stored_size = total_bytes;
        snap.encrypted = !password.empty();

        bool ok = save_snapshot(snap);
        if (ok && cb) {
            cb({static_cast<uint64_t>(total_files),
                static_cast<uint64_t>(total_files), "Backup complete", 0});
        }
        return ok;
    }

    bool restore_snapshot(const std::string& snapshot_id,
                          const std::string& output_dir,
                          const std::string& password,
                          ProgressCallback cb)
    {
        auto idx = load_index();
        auto it = idx.snapshots.find(snapshot_id);
        if (it == idx.snapshots.end()) return false;

        auto snap = load_snapshot(it->second);
        if (!snap) return false;

        std::filesystem::create_directories(output_dir);

        for (size_t i = 0; i < snap->files.size(); ++i) {
            auto& sf = snap->files[i];
            std::string file_rel = !sf.path.empty() ? sf.path : sf.name;
            if (cb) {
                cb({static_cast<uint64_t>(i),
                    static_cast<uint64_t>(snap->files.size()),
                    std::format("Restoring {}...", sf.name),
                    0});
            }

            // Sanitize path: prevent directory traversal (CWE-22)
            std::filesystem::path sanitized = std::filesystem::path(file_rel).relative_path();
            auto output = std::filesystem::weakly_canonical(
                std::filesystem::absolute(output_dir) / sanitized);
            if (output.string().find(std::filesystem::absolute(output_dir).string()) != 0) {
                spdlog::error("Path traversal detected in snapshot: {}", file_rel);
                continue;
            }
            std::filesystem::create_directories(output.parent_path());

            VaultOptions opts;
            opts.password = password;
            std::string pull_target = !sf.file_id.empty() ? sf.file_id : sf.name;
            if (!vault.pull(pull_target, output.string(), opts)) {
                spdlog::error("Failed to restore file: {}", sf.name);
            }
        }

        if (cb) {
            cb({static_cast<uint64_t>(snap->files.size()),
                static_cast<uint64_t>(snap->files.size()), "Restore complete", 0});
        }
        return true;
    }

    std::vector<Snapshot> list_snapshots() const {
        std::vector<Snapshot> result;
        auto idx = load_index();
        for (auto& [id, msg_id] : idx.snapshots) {
            auto snap = load_snapshot(msg_id);
            if (snap) result.push_back(std::move(*snap));
        }
        return result;
    }

    bool delete_snapshot(const std::string& snapshot_id) {
        return delete_snapshot_msg(snapshot_id);
    }

    bool prune_snapshots(const RetentionPolicy& policy) {
        auto idx = load_index();

        // F-14a: the selection itself is the pure GFS function in
        // models/retention.hpp (UTC buckets, keep_* fields only).
        // This adapter only loads the summaries, deletes what the
        // function selects, and reports partial failure honestly:
        // a snapshot that fails to load is never selected, so a
        // load failure fails toward keeping, not deleting.
        std::vector<SnapshotSummary> summaries;
        for (auto& [id, msg_id] : idx.snapshots) {
            auto snap = load_snapshot(msg_id);
            if (snap) summaries.push_back({snap->id, snap->created_at});
        }

        auto to_delete = select_snapshots_to_delete(
            summaries, policy, std::chrono::system_clock::now());

        bool all_ok = true;
        for (const auto& id : to_delete) {
            if (!delete_snapshot_msg(id)) {
                spdlog::error("Failed to delete snapshot during prune: {}", id);
                all_ok = false;
            }
        }
        return all_ok;
    }

    bool verify_snapshot(const std::string& snapshot_id, const std::string& password) {
        auto idx = load_index();
        auto it = idx.snapshots.find(snapshot_id);
        if (it == idx.snapshots.end()) return false;

        auto snap = load_snapshot(it->second);
        if (!snap) return false;

        // F-14b: verify EVERY file. The pre-fix code skipped
        // sf.incremental entries entirely — but an incremental
        // reference points at a real vault file, and it is
        // exactly what needs verifying; a wrongly-skipped file
        // must not be invisible to verify.
        for (auto& sf : snap->files) {
            if (!vault.verify_file(sf.name)) {
                spdlog::error("Verification failed: {}", sf.name);
                return false;
            }
        }
        return true;
    }
};

// ── Public API ────────────────────────────────────────────────────────
BackupEngine::BackupEngine(TeleVault& vault, ITelegramTransport& tg)
    : impl_(std::make_unique<Impl>(vault, tg)) {}
BackupEngine::~BackupEngine() = default;

bool BackupEngine::create_snapshot(const std::string& name,
                                   const std::vector<std::string>& paths,
                                   const std::string& password,
                                   bool incremental,
                                   ProgressCallback cb) {
    return impl_->create_snapshot(name, paths, password, incremental, std::move(cb));
}

bool BackupEngine::restore_snapshot(const std::string& id,
                                    const std::string& dir,
                                    const std::string& pw,
                                    ProgressCallback cb) {
    return impl_->restore_snapshot(id, dir, pw, std::move(cb));
}

std::vector<Snapshot> BackupEngine::list_snapshots() const {
    return impl_->list_snapshots();
}

bool BackupEngine::delete_snapshot(const std::string& id) {
    return impl_->delete_snapshot(id);
}

bool BackupEngine::prune_snapshots(const RetentionPolicy& policy) {
    return impl_->prune_snapshots(policy);
}

bool BackupEngine::verify_snapshot(const std::string& id, const std::string& pw) {
    return impl_->verify_snapshot(id, pw);
}

} // namespace tv

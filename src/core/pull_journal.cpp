#include "pull_journal.hpp"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace tv {

PullJournal::PullJournal(std::string output_path, std::string temp_path,
                         std::string file_hash, int64_t metadata_message_id,
                         uint64_t file_size)
    : output_path_(std::move(output_path)),
      temp_path_(std::move(temp_path)),
      file_hash_(std::move(file_hash)),
      metadata_message_id_(metadata_message_id),
      file_size_(file_size) {}

std::string PullJournal::journal_path_for(const std::string& output_path) {
    return output_path + ".tvt_pull.json";
}

std::optional<PullJournal> PullJournal::load_for(const std::string& output_path,
                                                 const std::string& file_hash,
                                                 int64_t metadata_message_id) {
    auto path = journal_path_for(output_path);
    if (!std::filesystem::exists(path)) return std::nullopt;

    try {
        std::ifstream f(path);
        if (!f) return std::nullopt;
        auto j = nlohmann::json::parse(f);

        PullJournal journal;
        journal.output_path_ = j.value("output_path", std::string{});
        journal.temp_path_ = j.value("temp_path", std::string{});
        journal.file_hash_ = j.value("file_hash", std::string{});
        journal.metadata_message_id_ = j.value("metadata_message_id", static_cast<int64_t>(0));
        journal.file_size_ = j.value("file_size", static_cast<uint64_t>(0));

        // Binding check: this journal must belong to the file
        // being pulled now, at this destination. Anything else
        // is stale — the caller starts fresh.
        if (journal.output_path_ != output_path ||
            journal.file_hash_ != file_hash ||
            journal.metadata_message_id_ != metadata_message_id ||
            journal.temp_path_.empty()) {
            return std::nullopt;
        }

        for (const auto& c : j.value("chunks", nlohmann::json::array())) {
            Region r;
            r.offset = c.value("offset", static_cast<uint64_t>(0));
            r.size = c.value("size", static_cast<uint64_t>(0));
            r.plain_hash = c.value("plain_hash", std::string{});
            journal.chunks_[c.value("index", static_cast<size_t>(0))] = r;
        }
        return journal;
    } catch (const std::exception& e) {
        spdlog::warn("PullJournal: ignoring unreadable journal {}: {}", path, e.what());
        return std::nullopt;
    }
}

void PullJournal::record_chunk(size_t chunk_index, uint64_t offset, uint64_t size,
                               std::string plain_hash) {
    chunks_[chunk_index] = Region{offset, size, std::move(plain_hash)};
}

bool PullJournal::save() const {
    if (output_path_.empty() || temp_path_.empty()) return false;
    try {
        nlohmann::json j;
        j["output_path"] = output_path_;
        j["temp_path"] = temp_path_;
        j["file_hash"] = file_hash_;
        j["metadata_message_id"] = metadata_message_id_;
        j["file_size"] = file_size_;
        j["chunks"] = nlohmann::json::array();
        for (const auto& [idx, r] : chunks_) {
            j["chunks"].push_back({{"index", idx},
                                   {"offset", r.offset},
                                   {"size", r.size},
                                   {"plain_hash", r.plain_hash}});
        }
        std::ofstream f(journal_path_for(output_path_), std::ios::trunc);
        if (!f) return false;
        f << j.dump(2);
        return static_cast<bool>(f);
    } catch (const std::exception& e) {
        spdlog::warn("PullJournal: failed to save journal for {}: {}", output_path_, e.what());
        return false;
    }
}

void PullJournal::remove() const {
    std::error_code ec;
    std::filesystem::remove(journal_path_for(output_path_), ec);
}

bool PullJournal::has_chunk(size_t chunk_index) const {
    return chunks_.contains(chunk_index);
}

std::optional<PullJournal::Region> PullJournal::region(size_t chunk_index) const {
    auto it = chunks_.find(chunk_index);
    if (it == chunks_.end()) return std::nullopt;
    return it->second;
}

} // namespace tv

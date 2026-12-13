#pragma once

#include <string>
#include <unordered_map>
#include <chrono>
#include <optional>
#include <nlohmann/json.hpp>

namespace tv {

struct VaultIndex {
    int64_t version{1};
    std::unordered_map<std::string, int64_t> files;
    // F-27: durable deletion tombstones — fid → the index version
    // that first carried the deletion. Deletion must be a
    // mergeable fact: the sync merge is union-only, so without
    // tombstones a removed entry is resurrected by the next save's
    // pre-sync (and by any peer's save). Serialised only when
    // non-empty (see to_json).
    std::unordered_map<std::string, int64_t> removed;
    double updated_at{0.0};

    static constexpr int64_t CURRENT_VERSION = 1;

    void add_file(const std::string& file_id, int64_t message_id) {
        files[file_id] = message_id;
        updated_at = std::chrono::duration<double>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::optional<int64_t> remove_file(const std::string& file_id) {
        auto it = files.find(file_id);
        if (it != files.end()) {
            int64_t msg_id = it->second;
            files.erase(it);
            updated_at = std::chrono::duration<double>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            return msg_id;
        }
        return std::nullopt;
    }
};

inline void to_json(nlohmann::json& j, const VaultIndex& idx) {
    j = nlohmann::json{
        {"version", idx.version},
        {"files", idx.files}
    };
    if (idx.updated_at > 0.0) {
        j["updated_at"] = idx.updated_at;
    }
    // F-27: emitted only when non-empty — a vault that never
    // removed anything keeps the exact pre-F-27 byte shape.
    if (!idx.removed.empty()) {
        j["removed"] = idx.removed;
    }
}

inline void from_json(const nlohmann::json& j, VaultIndex& idx) {
    if (j.contains("version") && !j["version"].is_null()) {
        idx.version = j["version"].get<int64_t>();
    } else {
        idx.version = 1;
    }

    idx.files.clear();
    if (j.contains("files") && j["files"].is_object()) {
        for (const auto& [key, val] : j["files"].items()) {
            if (!val.is_null() && val.is_number_integer()) {
                idx.files[key] = val.get<int64_t>();
            }
        }
    }

    idx.removed.clear();
    if (j.contains("removed") && j["removed"].is_object()) {
        for (const auto& [key, val] : j["removed"].items()) {
            if (!val.is_null() && val.is_number_integer()) {
                idx.removed[key] = val.get<int64_t>();
            }
        }
    }

    if (j.contains("updated_at") && !j["updated_at"].is_null()) {
        idx.updated_at = j["updated_at"].get<double>();
    } else {
        idx.updated_at = 0.0;
    }
}

} // namespace tv

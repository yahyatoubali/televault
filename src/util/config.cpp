#include "config.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace tv {

namespace {

// F-4: write `content` to `final_path` atomically (tmp + rename) with
// mode 0600 from the moment the file exists at its final path: the tmp
// file is chmodded BEFORE the rename, so the secret-bearing file never
// sits at its real path with looser permissions. (Windows: chmod is
// POSIX-only; the file is still written — Windows ACLs are out of
// scope, matching the tree's existing portability posture.)
bool write_private_atomic(const std::filesystem::path& final_path, const std::string& content) {
    std::error_code ec;
    std::filesystem::create_directories(final_path.parent_path(), ec);
    if (ec) return false;

    auto tmp = final_path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << content;
        f.flush();
        if (!f) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
#ifndef _WIN32
    if (::chmod(tmp.c_str(), 0600) != 0) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
#endif
    std::filesystem::rename(tmp, final_path, ec);
    return !ec;
}

// F-4 (G-2): create `dir` if needed and tighten it to 0700 whenever it
// grants group/other access — covers both fresh creation and the
// pre-existing loose directory on next start.
void ensure_private_dir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
#ifndef _WIN32
    struct stat st {};
    if (::stat(dir.c_str(), &st) == 0 && (st.st_mode & 0077) != 0) {
        ::chmod(dir.c_str(), 0700);
    }
#endif
}

} // namespace

ConfigManager& ConfigManager::instance() {
    static ConfigManager inst;
    return inst;
}

ConfigManager::ConfigManager() {
    config_.config_dir = resolve_xdg("XDG_CONFIG_HOME", ".config");
    config_.data_dir = resolve_xdg("XDG_DATA_HOME", ".local/share");
    config_path_ = config_.config_dir + "/televault/config.json";
}

std::string ConfigManager::resolve_xdg(const char* env, const char* fallback) const {
    if (auto* val = std::getenv(env)) return val;
    if (auto* home = std::getenv("HOME")) return std::string(home) + "/" + fallback;
    return "/tmp";
}

bool ConfigManager::load() {
    auto saved_config_dir = config_.config_dir;
    auto saved_data_dir = config_.data_dir;

    // Load main config
    {
        std::ifstream f(config_path_);
        if (f.is_open()) {
            try {
                nlohmann::json j;
                f >> j;

                // Backward compat: convert flat retry fields to nested
                if (!j.contains("retry") && j.contains("max_retries")) {
                    nlohmann::json r;
                    r["max_retries"] = (!j["max_retries"].is_null()) ? j["max_retries"].get<int>() : 5;
                    double rd = (j.contains("retry_delay") && !j["retry_delay"].is_null()) ? j["retry_delay"].get<double>() : 1.0;
                    r["base_delay_ms"] = static_cast<int>(rd * 1000);
                    r["max_delay_ms"] = r["base_delay_ms"];
                    r["jitter_factor"] = 0.1;
                    j["retry"] = std::move(r);
                }
                // Backward compat: convert flat low_resource fields to nested
                if (!j.contains("low_resource") && j.contains("low_resource_mode")) {
                    nlohmann::json lr;
                    lr["enabled"] = (!j["low_resource_mode"].is_null()) ? j["low_resource_mode"].get<bool>() : false;
                    lr["chunk_size"] = (j.contains("low_resource_chunk_size") && !j["low_resource_chunk_size"].is_null()) ? j["low_resource_chunk_size"].get<uint64_t>() : 33554432;
                    int par = (j.contains("low_resource_parallelism") && !j["low_resource_parallelism"].is_null()) ? j["low_resource_parallelism"].get<int>() : 2;
                    lr["parallel_uploads"] = par;
                    lr["parallel_downloads"] = par;
                    lr["hasher_threads"] = (j.contains("low_resource_hash_workers") && !j["low_resource_hash_workers"].is_null()) ? j["low_resource_hash_workers"].get<int>() : 1;
                    lr["sequential_download"] = true;
                    lr["max_no_compress_size"] = 524288000;
                    j["low_resource"] = std::move(lr);
                }

                // Backward compat: ensure telegram field exists
                if (!j.contains("telegram")) {
                    j["telegram"] = nlohmann::json{{"api_id", 0}, {"api_hash", ""}, {"phone", ""}};
                }

                config_ = j.template get<Config>();
            } catch (...) {
                config_.config_dir = saved_config_dir;
                config_.data_dir = saved_data_dir;
                return false;
            }
        }
    }

    // Restore config/data dirs (not serialized in JSON)
    config_.config_dir = saved_config_dir;
    config_.data_dir = saved_data_dir;

    // Load telegram credentials from telegram.json
    {
        auto tg_path = config_dir() + "/telegram.json";
        std::ifstream tg_f(tg_path);
        if (tg_f.is_open()) {
            try {
                nlohmann::json j;
                tg_f >> j;
                if (j.contains("api_id") && !j["api_id"].is_null()) config_.telegram.api_id = j["api_id"].get<int32_t>();
                if (j.contains("api_hash") && !j["api_hash"].is_null()) config_.telegram.api_hash = j["api_hash"].get<std::string>();
            } catch (...) {}
        }
    }

    return true;
}

void ConfigManager::save() const {
    ensure_private_dir(std::filesystem::path(config_path_).parent_path());
    nlohmann::json j = config_;
    if (!write_private_atomic(config_path_, j.dump(2))) {
        spdlog::error("Failed to save config to {}", config_path_);
    }
}

void ConfigManager::save_telegram() const {
    ensure_private_dir(config_dir());
    nlohmann::json j;
    j["api_id"] = config_.telegram.api_id;
    j["api_hash"] = config_.telegram.api_hash;
    auto path = std::filesystem::path(config_dir()) / "telegram.json";
    if (!write_private_atomic(path, j.dump(2))) {
        spdlog::error("Failed to save telegram credentials to {}", path.string());
    }
}

std::string ConfigManager::config_dir() const {
    return config_.config_dir + "/televault";
}

std::string ConfigManager::data_dir() const {
    return config_.data_dir + "/televault";
}

} // namespace tv

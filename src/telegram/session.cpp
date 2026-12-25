#include "session.hpp"
#include "../util/config.hpp"
#include <cstdlib>
#include <filesystem>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace tv {

namespace {

// F-4 (G-2): create `dir` if needed and tighten it to 0700 whenever it
// grants group/other access. The TDLib database directory holds live
// session/authorisation state, so it is created with 0700 before TDLib
// opens it, and a pre-existing loose directory is tightened on the
// next start (these getters run on every connect()).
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

SessionManager::SessionManager() {
    auto base = resolve_data_dir();
    db_dir_ = base + "/tdlib";
    files_dir_ = db_dir_ + "/files";

    auto& cfg = ConfigManager::instance();
    api_id_ = cfg.get().telegram.api_id;
    api_hash_ = cfg.get().telegram.api_hash;
    phone_ = cfg.get().telegram.phone;
}

std::string SessionManager::resolve_data_dir() {
    if (auto* home = std::getenv("XDG_DATA_HOME")) {
        return std::string(home) + "/televault";
    }
    if (auto* home = std::getenv("HOME")) {
        return std::string(home) + "/.local/share/televault";
    }
    return "/tmp/televault";
}

std::string SessionManager::db_dir() const {
    ensure_private_dir(db_dir_);
    return db_dir_;
}

std::string SessionManager::files_dir() const {
    ensure_private_dir(files_dir_);
    return files_dir_;
}

bool SessionManager::has_api_credentials() const {
    return api_id_ > 0 && !api_hash_.empty();
}

bool SessionManager::save_api_credentials(int32_t api_id, const std::string& api_hash, const std::string& phone) {
    api_id_ = api_id;
    api_hash_ = api_hash;
    phone_ = phone;

    auto& cfg = ConfigManager::instance();
    auto config = cfg.get();
    config.telegram.api_id = api_id;
    config.telegram.api_hash = api_hash;
    config.telegram.phone = phone;
    cfg.set(config);
    cfg.save();
    cfg.save_telegram();
    return true;
}

void SessionManager::clear() {
    api_id_ = 0;
    api_hash_.clear();
    phone_.clear();
    auto& cfg = ConfigManager::instance();
    auto config = cfg.get();
    config.telegram = {};
    cfg.set(config);
    cfg.save();
    // F-5: telegram.json is loaded separately by ConfigManager::load()
    // and would resurrect the credentials on the next start — deleting
    // it (and a crashed save's .tmp sibling) is the point of logout.
    // A missing file is success, not an error.
    std::error_code ec;
    std::filesystem::remove(cfg.config_dir() + "/telegram.json", ec);
    std::filesystem::remove(cfg.config_dir() + "/telegram.json.tmp", ec);
    std::filesystem::remove_all(db_dir_);
}

} // namespace tv

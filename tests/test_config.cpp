// F-4 regression suite: secret-bearing files and directories land
// with private permissions (config.json / telegram.json 0600, config
// and journal state private) — including the pre-existing loose file,
// which must tighten on its next save.
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "core/journal.hpp"
#include "util/config.hpp"

using namespace tv;

namespace {

// Point XDG at a fresh temp root BEFORE the ConfigManager singleton is
// first constructed (its paths are resolved in the constructor).
struct TestEnv {
    std::filesystem::path root;
    TestEnv() {
        root = std::filesystem::temp_directory_path() /
               ("tv_test_config_" + std::to_string(::getpid()));
        std::filesystem::remove_all(root);
        setenv("XDG_CONFIG_HOME", (root / "config").string().c_str(), 1);
        setenv("XDG_DATA_HOME", (root / "data").string().c_str(), 1);
    }
};
const TestEnv g_env;

int mode_of(const std::filesystem::path& p) {
#ifdef _WIN32
    return 0;
#else
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0) return -1;
    return static_cast<int>(st.st_mode & 0777);
#endif
}

std::filesystem::path config_json_path() {
    return std::filesystem::path(ConfigManager::instance().config_dir()) / "config.json";
}

void seed_credentials() {
    auto& mgr = ConfigManager::instance();
    auto cfg = mgr.get();
    cfg.telegram.api_id = 12345;
    cfg.telegram.api_hash = "sentinel-hash";
    mgr.set(cfg);
}

} // namespace

TEST(ConfigPermissions, ConfigFileIs0600AfterSave) {
    seed_credentials();
    ConfigManager::instance().save();
    auto p = config_json_path();
    ASSERT_TRUE(std::filesystem::exists(p));
#ifndef _WIN32
    EXPECT_EQ(mode_of(p), 0600);
#endif
}

TEST(ConfigPermissions, TelegramFileIs0600AfterSaveTelegram) {
    seed_credentials();
    ConfigManager::instance().save_telegram();
    auto p = std::filesystem::path(ConfigManager::instance().config_dir()) / "telegram.json";
    ASSERT_TRUE(std::filesystem::exists(p));
#ifndef _WIN32
    EXPECT_EQ(mode_of(p), 0600);
#endif
}

TEST(ConfigPermissions, PreLoosenedConfigTightensOnSave) {
    auto p = config_json_path();
    std::filesystem::create_directories(p.parent_path());
    {
        std::ofstream f(p);
        f << "{\"sentinel\": true}";
    }
#ifndef _WIN32
    ::chmod(p.c_str(), 0644);
    ASSERT_EQ(mode_of(p), 0644);
#endif
    seed_credentials();
    ConfigManager::instance().save();
#ifndef _WIN32
    EXPECT_EQ(mode_of(p), 0600);
#endif
    std::ifstream f(p);
    std::string body((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    EXPECT_NE(body.find("sentinel-hash"), std::string::npos)
        << "saved content is not the new config: " << body;
}

TEST(ConfigPermissions, SavedFilesRoundTripThroughLoad) {
    seed_credentials();
    auto& mgr = ConfigManager::instance();
    mgr.save();
    mgr.save_telegram();
    ASSERT_TRUE(mgr.load());
    EXPECT_EQ(mgr.get().telegram.api_id, 12345);
    EXPECT_EQ(mgr.get().telegram.api_hash, "sentinel-hash");
}

TEST(ConfigPermissions, ConfigDirIs0700AfterSave) {
    seed_credentials();
    ConfigManager::instance().save();
#ifndef _WIN32
    EXPECT_EQ(mode_of(ConfigManager::instance().config_dir()), 0700);
#endif
}

TEST(ConfigPermissions, JournalFileIs0600AfterSave) {
    UploadJournal journal("/tmp/some file.bin", "deadbeefhash", 42, 7);
    ASSERT_TRUE(journal.save());
    auto p = std::filesystem::path(UploadJournal::journal_dir()) / "deadbeefhash.json";
    ASSERT_TRUE(std::filesystem::exists(p));
#ifndef _WIN32
    EXPECT_EQ(mode_of(p), 0600);
#endif
    journal.remove();
}

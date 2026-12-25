// F-14b — incremental snapshot round-trip over FakeTransport.
//
// First incremental snapshot uploads both files. One file's
// content is then changed AT THE SAME SIZE (the case the old
// name-only rule silently lost). The second incremental
// snapshot must upload the changed file, must NOT upload the
// untouched file, must record the changed file's Blake3 hash
// and mtime, and must verify — including the referenced
// (incremental) entry, which verify used to skip.

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "../src/backup/engine.hpp"
#include "../src/chunker/hash.hpp"
#include "../src/core/vault.hpp"
#include "../src/util/config.hpp"
#include "fake_transport.hpp"

namespace fs = std::filesystem;
using tv::test::FakeTransport;

namespace {

constexpr int64_t CHAT = -1001234567890LL;

struct BackupEnv : ::testing::Environment {
    fs::path root;
    void SetUp() override {
        root = fs::temp_directory_path() / "televault_f14b_env";
        fs::remove_all(root);
        fs::create_directories(root / "config");
        fs::create_directories(root / "data");
        ::setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
        ::setenv("XDG_DATA_HOME", (root / "data").c_str(), 1);
        ::setenv("HOME", root.c_str(), 1);
    }
};
bool registered = [] {
    ::testing::AddGlobalTestEnvironment(new BackupEnv);
    return true;
}();

class BackupIncremental : public ::testing::Test {
protected:
    fs::path dir;
    std::unique_ptr<FakeTransport> fake;
    std::unique_ptr<tv::TeleVault> vault;
    std::unique_ptr<tv::BackupEngine> engine;
    fs::path src;

    void SetUp() override {
        dir = fs::temp_directory_path() /
              ("tv_f14b_" + std::to_string(::getpid()) + "_" +
               ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(dir);
        fs::create_directories(dir);

        tv::Config cfg = tv::ConfigManager::instance().get();
        cfg.channel_id = CHAT;
        cfg.index_msg_id = 0;
        cfg.snapshot_index_msg_id = 0;
        tv::ConfigManager::instance().set(cfg);

        fake = std::make_unique<FakeTransport>(dir / "files");
        vault = std::make_unique<tv::TeleVault>(*fake);
        ASSERT_TRUE(vault->initialize(CHAT));
        engine = std::make_unique<tv::BackupEngine>(*vault, *fake);

        src = dir / "tree";
        fs::create_directories(src);
        write("keep.txt", std::string(64, 'K'));
        write("change.txt", std::string(64, '1'));
    }

    void TearDown() override {
        engine.reset();
        vault.reset();
        fake.reset();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void write(const std::string& name, const std::string& content) {
        std::ofstream(src / name, std::ios::binary) << content;
    }

    int chunk_uploads() const {
        int n = 0;
        for (const auto& c : fake->calls) {
            if (c.op == "send_file_with_id") ++n;
        }
        return n;
    }

    tv::Snapshot find_snapshot(const std::string& name) {
        for (auto& s : engine->list_snapshots()) {
            if (s.name == name) return s;
        }
        return {};
    }
};

TEST_F(BackupIncremental, SameSizeContentChangeIsReuploaded) {
    ASSERT_TRUE(engine->create_snapshot("one", {src.string()}, "pw", /*incremental=*/true));

    // Change one file's content at exactly the same size.
    write("change.txt", std::string(64, '2'));
    fake->clear_log();

    ASSERT_TRUE(engine->create_snapshot("two", {src.string()}, "pw", /*incremental=*/true));

    // Exactly one chunk upload happened in snapshot two: the
    // changed file's single chunk. The untouched file was
    // referenced, not uploaded.
    EXPECT_EQ(chunk_uploads(), 1);

    auto snap2 = find_snapshot("two");
    ASSERT_EQ(snap2.files.size(), 2u);
    const tv::SnapshotFile* changed = nullptr;
    const tv::SnapshotFile* kept = nullptr;
    for (const auto& f : snap2.files) {
        if (f.name == "change.txt") changed = &f;
        if (f.name == "keep.txt") kept = &f;
    }
    ASSERT_NE(changed, nullptr);
    ASSERT_NE(kept, nullptr);

    // The changed file was uploaded by this snapshot (not a
    // reference) and carries its real hash + mtime.
    EXPECT_FALSE(changed->incremental);
    EXPECT_EQ(changed->hash, tv::hash_file((src / "change.txt").string()));
    auto ftime = fs::last_write_time(src / "change.txt");
    auto expected_mtime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    auto drift = std::chrono::duration_cast<std::chrono::seconds>(
        changed->modified_at - expected_mtime).count();
    EXPECT_LE(drift < 0 ? -drift : drift, 5);

    // The untouched file is a true incremental reference.
    EXPECT_TRUE(kept->incremental);

    // Verify covers every file, referenced ones included.
    EXPECT_TRUE(engine->verify_snapshot(snap2.id, "pw"));
}

} // namespace

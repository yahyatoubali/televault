// F-19a — pull per-chunk retry + chunk-granularity resume.
//
// Characterisation (recorded before the fix): today's pull has
// no retry (one transient chunk failure fails the whole pull,
// one attempt only) and no resume (the temp is deleted on
// failure, so a re-run re-downloads every chunk). Cases (i),
// (iii) and (iv) FAIL on the pre-fix code — that failure is the
// characterisation evidence. Cases (ii) and (v) pin behaviour
// that is already correct today (corruption is not retried; a
// clean pull leaves nothing behind) and must keep passing.

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <unistd.h>

#include "../src/core/vault.hpp"
#include "../src/util/config.hpp"
#include "fake_transport.hpp"

namespace fs = std::filesystem;
using tv::test::FakeTransport;

namespace {

constexpr int64_t CHAT = -1001234567890LL;

struct PullFixture {
    fs::path root;
    std::shared_ptr<FakeTransport> fake;
    std::unique_ptr<tv::TeleVault> vault;
    std::vector<int64_t> chunk_mids;  // per chunk index

    explicit PullFixture(const char* tag) {
        root = fs::temp_directory_path() /
               ("tv_f19a_" + std::string(tag) + "_" + std::to_string(::getpid()));
        fs::remove_all(root);
        fs::create_directories(root);
        ::setenv("XDG_CONFIG_HOME", root.c_str(), 1);
        ::setenv("XDG_DATA_HOME", root.c_str(), 1);

        auto cfg = tv::ConfigManager::instance().get();
        cfg.channel_id = CHAT;
        cfg.chunk_size = 64 * 1024;
        // Fast, deterministic retry policy for the tests.
        cfg.retry.max_retries = 3;
        cfg.retry.base_delay_ms = 1;
        cfg.retry.max_delay_ms = 10;
        cfg.retry.jitter_factor = 0.0;
        tv::ConfigManager::instance().set(cfg);

        fake = std::make_shared<FakeTransport>();
        vault = std::make_unique<tv::TeleVault>(*fake);
    }

    ~PullFixture() {
        vault.reset();
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    // Push a 300 KB file → 5 chunks at 64 KB (fastcdc off).
    std::string push_five_chunks() {
        EXPECT_TRUE(vault->initialize(CHAT));
        std::string content(300 * 1024, '\0');
        for (size_t i = 0; i < content.size(); ++i) {
            content[i] = static_cast<char>((i * 31 + 7) % 251);
        }
        auto src = root / "a.bin";
        std::ofstream(src, std::ios::binary) << content;
        tv::VaultOptions opts;
        opts.password = "";
        opts.encrypted = false;
        opts.compressed = false;
        opts.fastcdc = false;
        EXPECT_TRUE(vault->push(src.string(), opts));
        auto meta = vault->get_file_info("a.bin");
        EXPECT_TRUE(meta.has_value());
        chunk_mids.clear();
        for (const auto& ci : meta->chunks) {
            chunk_mids.push_back(ci.message_id != 0 ? ci.message_id
                                                    : meta->metadata_message_id);
        }
        EXPECT_EQ(chunk_mids.size(), 5u);
        return content;
    }

    fs::path out_path() const { return root / "out.bin"; }

    bool pull() {
        tv::VaultOptions opts;
        opts.password = "";
        opts.fastcdc = false;
        return vault->pull("a.bin", out_path().string(), opts, nullptr);
    }

    std::string read_out() const {
        std::ifstream f(out_path(), std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)),
                           std::istreambuf_iterator<char>());
    }

    int attempts(int64_t mid) const {
        auto it = fake->download_attempts.find(mid);
        return it == fake->download_attempts.end() ? 0 : it->second;
    }

    std::map<int64_t, int> attempts_snapshot() const { return fake->download_attempts; }

    fs::path journal_path() const { return root / "out.bin.tvt_pull.json"; }

    fs::path find_temp() const {
        for (const auto& e : fs::directory_iterator(root)) {
            auto name = e.path().filename().string();
            if (name.starts_with("out.bin.tvt_tmp.")) return e.path();
        }
        return {};
    }
};

TEST(PullResume, RetriesTransientChunkFailure) {
    PullFixture fx("retry");
    auto content = fx.push_five_chunks();
    int64_t mid = fx.chunk_mids[2];
    fx.fake->fail_downloads_remaining[mid] = 2;  // fail twice, then succeed
    EXPECT_TRUE(fx.pull());
    EXPECT_EQ(fx.attempts(mid), 3);
    EXPECT_EQ(fx.read_out(), content);
}

TEST(PullResume, HashFailureNotRetried) {
    PullFixture fx("corrupt");
    fx.push_five_chunks();
    int64_t mid = fx.chunk_mids[1];
    fx.fake->corrupt_next_download[mid] = true;
    EXPECT_FALSE(fx.pull());
    EXPECT_EQ(fx.attempts(mid), 1);
}

TEST(PullResume, ResumeAfterFailureSkipsVerifiedChunks) {
    PullFixture fx("resume");
    auto content = fx.push_five_chunks();
    int64_t bad = fx.chunk_mids[4];
    fx.fake->fail_downloads_remaining[bad] = 100;  // permanent failure
    EXPECT_FALSE(fx.pull());
    // Download-stage failure keeps the temp + journal for resume.
    EXPECT_TRUE(fs::exists(fx.journal_path()));
    EXPECT_FALSE(fx.find_temp().empty());

    auto before = fx.attempts_snapshot();
    fx.fake->fail_downloads_remaining[bad] = 0;  // channel recovers
    EXPECT_TRUE(fx.pull());
    EXPECT_EQ(fx.read_out(), content);
    // Chunks 0..3 were verified from the temp: NOT re-downloaded.
    for (size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(fx.attempts(fx.chunk_mids[i]), before[fx.chunk_mids[i]])
            << "chunk " << i << " must not be re-downloaded";
    }
    EXPECT_GT(fx.attempts(bad), before[bad]);
    // Success removes the journal and commits the output.
    EXPECT_FALSE(fs::exists(fx.journal_path()));
    EXPECT_TRUE(fs::exists(fx.out_path()));
}

TEST(PullResume, ResumeRejectsTamperedRegion) {
    PullFixture fx("tamper");
    auto content = fx.push_five_chunks();
    int64_t bad = fx.chunk_mids[4];
    fx.fake->fail_downloads_remaining[bad] = 100;
    EXPECT_FALSE(fx.pull());
    auto temp = fx.find_temp();
    ASSERT_FALSE(temp.empty());
    // Tamper one byte inside chunk 1's region [64K, 128K).
    {
        std::fstream f(temp, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(64 * 1024 + 10);
        char c = 0;
        f.seekg(64 * 1024 + 10);
        f.get(c);
        f.seekp(64 * 1024 + 10);
        f.put(static_cast<char>(c ^ 0xFF));
    }
    auto before = fx.attempts_snapshot();
    fx.fake->fail_downloads_remaining[bad] = 0;
    EXPECT_TRUE(fx.pull());
    EXPECT_EQ(fx.read_out(), content);
    // Chunk 1's region failed its re-hash: re-downloaded.
    EXPECT_GT(fx.attempts(fx.chunk_mids[1]), before[fx.chunk_mids[1]]);
    // Chunks 0, 2, 3 stayed verified: not re-downloaded.
    for (size_t i : {0u, 2u, 3u}) {
        EXPECT_EQ(fx.attempts(fx.chunk_mids[i]), before[fx.chunk_mids[i]])
            << "chunk " << i << " must not be re-downloaded";
    }
}

TEST(PullResume, CleanPullLeavesNoJournalOrTemp) {
    PullFixture fx("clean");
    auto content = fx.push_five_chunks();
    EXPECT_TRUE(fx.pull());
    EXPECT_EQ(fx.read_out(), content);
    EXPECT_FALSE(fs::exists(fx.journal_path()));
    EXPECT_TRUE(fx.find_temp().empty());
}

} // namespace

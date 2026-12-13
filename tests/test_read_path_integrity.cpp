// F-12 regression: every read path applies pull's integrity checks.
// A substituted, reordered or bit-flipped chunk must fail on cat,
// read_first_chunk and read_byte_range — not just on pull — while a
// clean vault and a legacy entry (no original_hash) still read fine.
//
// Needs F-13(a)'s FakeTransport + seam; CMake registration is guarded
// on fake_transport.hpp, like F-8's push/pull suite.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

#include "core/vault.hpp"
#include "fake_transport.hpp"
#include "util/config.hpp"

using namespace tv;
namespace fs = std::filesystem;

namespace {

struct IntegrityFixture {
    fs::path root;
    test::FakeTransport fake;
    std::unique_ptr<TeleVault> vault;
    static constexpr int64_t CHAT = -1001234567890LL;

    IntegrityFixture() {
        root = fs::temp_directory_path() /
               ("tv_integrity_" + std::to_string(::getpid()) + "_" +
                std::to_string(reinterpret_cast<uintptr_t>(this)));
        fs::remove_all(root);
        fs::create_directories(root);
        ::setenv("XDG_CONFIG_HOME", root.c_str(), 1);
        ::setenv("XDG_DATA_HOME", root.c_str(), 1);
        auto cfg = ConfigManager::instance().get();  // copy: get() is const
        cfg.channel_id = CHAT;
        cfg.chunk_size = 64 * 1024;
        cfg.encryption = true;
        cfg.compression = true;
        ConfigManager::instance().set(cfg);
        fake.set_channel(CHAT);
        vault = std::make_unique<TeleVault>(fake);
        // Production flow (the CLI) initializes the vault — loading
        // the index — before any push; without it push dereferences
        // a null index manager (gate-build segfault, seam-f8 run).
        EXPECT_TRUE(vault->initialize(CHAT));
    }
    ~IntegrityFixture() { fs::remove_all(root); }

    fs::path write_file(const std::string& name, uint64_t size, uint8_t seed) {
        auto p = root / name;
        std::ofstream f(p, std::ios::binary);
        std::vector<uint8_t> block(8192);
        for (size_t i = 0; i < block.size(); ++i) block[i] = static_cast<uint8_t>(seed + (i % 241));
        uint64_t left = size;
        while (left > 0) {
            auto n = static_cast<std::streamsize>(std::min<uint64_t>(left, block.size()));
            f.write(reinterpret_cast<const char*>(block.data()), n);
            left -= static_cast<uint64_t>(n);
        }
        return p;
    }

    void push_pair() {
        VaultOptions opts;
        opts.password = "integrity-pw";
        ASSERT_TRUE(vault->push(write_file("a.bin", 150 * 1024, 11).string(), opts));
        ASSERT_TRUE(vault->push(write_file("b.bin", 50 * 1024, 77).string(), opts));
    }

    std::vector<uint8_t>& chunk_bytes(const std::string& name, size_t idx) {
        auto info = vault->get_file_info(name);
        if (!info || idx >= info->chunks.size()) throw std::runtime_error("no such chunk");
        return fake.messages.at(info->chunks[idx].message_id).bytes;
    }

    VaultOptions pw() const {
        VaultOptions o;
        o.password = "integrity-pw";
        return o;
    }

    bool cat_capturing(std::string& out) {
        std::ostringstream ss;
        auto* old = std::cout.rdbuf(ss.rdbuf());
        bool ok = vault->cat("a.bin", pw());
        std::cout.rdbuf(old);
        out = ss.str();
        return ok;
    }
};

} // namespace

TEST(ReadPathIntegrity, SubstitutedChunkFailsEverywhere) {
    IntegrityFixture fx;
    fx.push_pair();
    // B's only chunk into A's middle slot (same password, valid GCM
    // under its own metadata — but not A's chunk).
    fx.chunk_bytes("a.bin", 1) = fx.chunk_bytes("b.bin", 0);
    std::string out;
    EXPECT_FALSE(fx.cat_capturing(out)) << "cat served a substituted chunk";
    EXPECT_FALSE(fx.vault->read_byte_range("a.bin", 70000, 80000, fx.pw()).has_value());
    auto dst = fx.root / "a_out.bin";
    EXPECT_FALSE(fx.vault->pull("a.bin", dst.string(), fx.pw()));
    // Precision: chunk 0 is intact, so read_first_chunk still works.
    EXPECT_TRUE(fx.vault->read_first_chunk("a.bin", fx.pw()).has_value());
}

TEST(ReadPathIntegrity, ReorderedChunksFailEverywhere) {
    IntegrityFixture fx;
    fx.push_pair();
    std::swap(fx.chunk_bytes("a.bin", 0), fx.chunk_bytes("a.bin", 2));
    std::string out;
    EXPECT_FALSE(fx.cat_capturing(out));
    EXPECT_FALSE(fx.vault->read_first_chunk("a.bin", fx.pw()).has_value());
    EXPECT_FALSE(fx.vault->read_byte_range("a.bin", 0, 1000, fx.pw()).has_value());
    auto dst = fx.root / "a_out.bin";
    EXPECT_FALSE(fx.vault->pull("a.bin", dst.string(), fx.pw()));
}

TEST(ReadPathIntegrity, BitFlippedCiphertextFailsEverywhere) {
    IntegrityFixture fx;
    fx.push_pair();
    fx.chunk_bytes("a.bin", 0).at(10) ^= 0xFF;
    std::string out;
    EXPECT_FALSE(fx.cat_capturing(out));
    EXPECT_FALSE(fx.vault->read_first_chunk("a.bin", fx.pw()).has_value());
    EXPECT_FALSE(fx.vault->read_byte_range("a.bin", 0, 1000, fx.pw()).has_value());
}

TEST(ReadPathIntegrity, CleanVaultReadsByteIdentically) {
    IntegrityFixture fx;
    fx.push_pair();
    std::string out;
    ASSERT_TRUE(fx.cat_capturing(out));
    EXPECT_EQ(out.size(), 150u * 1024);
    auto first = fx.vault->read_first_chunk("a.bin", fx.pw());
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->size(), 64u * 1024);
    auto range = fx.vault->read_byte_range("a.bin", 100, 199, fx.pw());
    ASSERT_TRUE(range.has_value());
    EXPECT_EQ(range->size(), 100u);
    EXPECT_EQ(std::string(range->begin(), range->end()), out.substr(100, 100));
    auto dst = fx.root / "a_out.bin";
    ASSERT_TRUE(fx.vault->pull("a.bin", dst.string(), fx.pw()));
    EXPECT_EQ(fs::file_size(dst), 150u * 1024);
}

// Legacy shape: metadata written before original_hash existed. The
// .json-style metadata messages in the fake are edited to blank every
// chunk's original_hash; a fresh vault over the same channel must
// still pull successfully (nothing to check != failed check).
TEST(ReadPathIntegrity, LegacyEntryWithoutOriginalHashStillReads) {
    IntegrityFixture fx;
    fx.push_pair();
    int blanked = 0;
    for (auto& [id, msg] : fx.fake.messages) {
        if (msg.text.find("\"chunks\"") == std::string::npos) continue;
        try {
            auto j = nlohmann::json::parse(msg.text);
            if (!j.contains("chunks")) continue;
            for (auto& c : j["chunks"]) {
                if (c.contains("original_hash")) {
                    c.erase("original_hash");
                    ++blanked;
                }
            }
            msg.text = j.dump();
        } catch (...) {
            // not a metadata message; leave it
        }
    }
    ASSERT_GT(blanked, 0) << "fixture failed to produce a legacy-shaped entry";
    fx.vault = std::make_unique<TeleVault>(fx.fake); // reload from the channel
    ASSERT_TRUE(fx.vault->initialize(IntegrityFixture::CHAT));
    auto dst = fx.root / "a_out.bin";
    EXPECT_TRUE(fx.vault->pull("a.bin", dst.string(), fx.pw()));
    EXPECT_EQ(fs::file_size(dst), 150u * 1024);
}

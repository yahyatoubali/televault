// F-8 behavioural tests: push honours the CONFIGURED chunk size, and
// the default boundary is exactly the historical one (256 MB).
//
// NOTE: this suite needs the F-13(a) FakeTransport and the seam's
// ITelegramTransport-based TeleVault, so its CMake registration is
// guarded on fake_transport.hpp being present — it activates where
// the F-8 and F-13(a) branches meet, per the F-8 spec's harness note.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "core/vault.hpp"
#include "fake_transport.hpp"
#include "util/config.hpp"

using namespace tv;
namespace fs = std::filesystem;

namespace {

struct ChunkFixture {
    fs::path root;
    test::FakeTransport fake;
    std::unique_ptr<TeleVault> vault;

    explicit ChunkFixture(uint64_t chunk_size) {
        root = fs::temp_directory_path() /
               ("tv_chunk_test_" + std::to_string(::getpid()) + "_" +
                std::to_string(reinterpret_cast<uintptr_t>(this)));
        fs::remove_all(root);
        fs::create_directories(root);
        ::setenv("XDG_CONFIG_HOME", root.c_str(), 1);
        ::setenv("XDG_DATA_HOME", root.c_str(), 1);
        auto cfg = ConfigManager::instance().get();  // copy: get() is const
        cfg.channel_id = -1001234567890LL;
        cfg.chunk_size = chunk_size;
        cfg.encryption = true;
        cfg.compression = true;
        ConfigManager::instance().set(cfg);
        fake.set_channel(cfg.channel_id);
        vault = std::make_unique<TeleVault>(fake);
        // Production flow (the CLI) initializes the vault — loading
        // the index — before any push; without it push dereferences
        // a null index manager (gate-build segfault in
        // find_existing_chunk, this run).
        EXPECT_TRUE(vault->initialize(cfg.channel_id));
    }
    ~ChunkFixture() { fs::remove_all(root); }

    fs::path write_file(const std::string& name, uint64_t size, uint8_t seed = 7) {
        auto p = root / name;
        std::ofstream f(p, std::ios::binary);
        std::vector<uint8_t> block(1 << 20);
        for (size_t i = 0; i < block.size(); ++i) block[i] = static_cast<uint8_t>(seed + i % 251);
        uint64_t left = size;
        while (left > 0) {
            auto n = static_cast<std::streamsize>(std::min<uint64_t>(left, block.size()));
            f.write(reinterpret_cast<const char*>(block.data()), n);
            left -= static_cast<uint64_t>(n);
        }
        return p;
    }
};

} // namespace

TEST(ChunkPushPull, PushHonoursConfiguredChunkSizeAndPullRoundTrips) {
    ChunkFixture fx(64 * 1024);
    auto src = fx.write_file("data.bin", 200 * 1024);
    VaultOptions opts;
    opts.password = "chunk-config-test";
    ASSERT_TRUE(fx.vault->push(src.string(), opts));
    auto info = fx.vault->get_file_info("data.bin");
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->chunks.size(), 4u) << "200 KB at 64 KB chunks = 4 chunks (64/64/64/8)";

    auto out = fx.root / "restored.bin";
    ASSERT_TRUE(fx.vault->pull("data.bin", out.string(), opts));
    EXPECT_EQ(fs::file_size(out), 200u * 1024);
    std::ifstream a(src, std::ios::binary), b(out, std::ios::binary);
    std::string sa((std::istreambuf_iterator<char>(a)), std::istreambuf_iterator<char>());
    std::string sb((std::istreambuf_iterator<char>(b)), std::istreambuf_iterator<char>());
    EXPECT_EQ(sa, sb);
}

// The value-preservation proof: at the default config, a 256 MB + 1
// file splits into exactly {256 MB, 1 byte} — the split the hardcoded
// code produced before F-8. (Unencrypted + uncompressed so the stored
// chunk sizes are the raw chunk sizes.)
TEST(ChunkPushPull, DefaultBoundaryIs256MBPlusOne) {
    ChunkFixture fx(256ull * 1024 * 1024);
    auto src = fx.write_file("big.bin", 256ull * 1024 * 1024 + 1);
    VaultOptions opts;
    opts.encrypted = false;
    opts.compressed = false;
    opts.fastcdc = false;  // the fixed-size path is the one whose
    // boundary this proves; FastCDC (the default) content-defines
    // its own boundaries above 4 MB (gate run: 9 CDC chunks).
    ASSERT_TRUE(fx.vault->push(src.string(), opts));
    auto info = fx.vault->get_file_info("big.bin");
    ASSERT_TRUE(info.has_value());
    ASSERT_EQ(info->chunks.size(), 2u);
    EXPECT_EQ(info->chunks[0].size, 256ull * 1024 * 1024);
    EXPECT_EQ(info->chunks[1].size, 1u);
}

// F-8: chunk size has ONE source (Config) and ONE resolution point.
// Values are preserved exactly from the pre-F-8 behaviour: 256 MB
// default, 32 MB low-resource.
#include <gtest/gtest.h>

#include "chunker/chunker.hpp"
#include "models/config.hpp"

using namespace tv;

TEST(ChunkConfig, DefaultResolvesTo256MB) {
    Config cfg;
    EXPECT_EQ(effective_chunk_size(cfg), 256ull * 1024 * 1024);
}

TEST(ChunkConfig, LowResourceResolvesToConfiguredValue) {
    Config cfg;
    cfg.low_resource.enabled = true;
    EXPECT_EQ(effective_chunk_size(cfg), 32ull * 1024 * 1024);
    cfg.low_resource.chunk_size = 8ull * 1024 * 1024;
    EXPECT_EQ(effective_chunk_size(cfg), 8ull * 1024 * 1024);
}

TEST(ChunkConfig, CustomConfiguredSizeIsHonoured) {
    Config cfg;
    cfg.chunk_size = 64ull * 1024 * 1024;
    EXPECT_EQ(effective_chunk_size(cfg), 64ull * 1024 * 1024);
}

TEST(ChunkConfig, OversizeIsClampedToTheCeiling) {
    Config cfg;
    cfg.chunk_size = 300ull * 1024 * 1024;
    EXPECT_EQ(effective_chunk_size(cfg), MAX_CHUNK_SIZE);
    EXPECT_EQ(MAX_CHUNK_SIZE, 256ull * 1024 * 1024);
}

TEST(ChunkConfig, ZeroFallsBackInsteadOfStalling) {
    Config cfg;
    cfg.chunk_size = 0;
    EXPECT_EQ(effective_chunk_size(cfg), 256ull * 1024 * 1024);
    cfg.low_resource.enabled = true;
    cfg.low_resource.chunk_size = 0;
    EXPECT_EQ(effective_chunk_size(cfg), 32ull * 1024 * 1024);
}

TEST(ChunkConfig, LowResourceConstantIsAnAliasNotASecondLiteral) {
    EXPECT_EQ(LOW_RESOURCE_CHUNK_SIZE, kDefaultLowResourceChunkSize);
    EXPECT_EQ(LowResourceConfig{}.chunk_size, kDefaultLowResourceChunkSize);
}

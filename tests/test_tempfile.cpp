// F-7 regression suite: the shared safe-temp helper.
// Names are CSPRNG, creation is O_EXCL at 0600, and a pre-planted file
// at a candidate name is never truncated or followed.
#include <gtest/gtest.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <unistd.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "util/tempfile.hpp"

using namespace tv;

namespace {

std::filesystem::path fresh_dir(const std::string& tag) {
    auto dir = std::filesystem::temp_directory_path() /
               ("tv_test_tempfile_" + tag + "_" + std::to_string(::getpid()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

int mode_of(const std::filesystem::path& p) {
#ifdef _WIN32
    return 0;
#else
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0) return -1;
    return static_cast<int>(st.st_mode & 0777);
#endif
}

std::string hex_of(const std::array<uint8_t, 8>& b) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%02x%02x%02x%02x%02x%02x%02x%02x",
                  b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
    return std::string(buf, 16);
}

} // namespace

TEST(TempFile, ThousandCreationsAreDistinctPrivateAndWritable) {
    auto dir = fresh_dir("bulk");
    std::set<std::string> names;
    for (int i = 0; i < 1000; ++i) {
        auto t = create_unique_temp(dir, "bulk_");
        ASSERT_TRUE(t.has_value()) << "creation " << i << " failed";
        names.insert(t->path.filename().string());
        t->stream << "x";
        t->stream.flush();
        EXPECT_TRUE(t->stream.good());
#ifndef _WIN32
        EXPECT_EQ(mode_of(t->path), 0600);
#endif
        std::filesystem::remove(t->path);
    }
    EXPECT_EQ(names.size(), 1000u);
    std::filesystem::remove_all(dir);
}

TEST(TempFile, PrePlantedCandidateIsNeverTruncated) {
    auto dir = fresh_dir("plant");
    const std::array<uint8_t, 8> planted_bytes{0xde, 0xad, 0xbe, 0xef, 0, 1, 2, 3};
    const std::array<uint8_t, 8> next_bytes{9, 9, 9, 9, 9, 9, 9, 9};
    auto planted = dir / ("pfx_" + hex_of(planted_bytes) + ".bin");
    {
        std::ofstream f(planted);
        f << "precious";
    }
    // Forced-collision RNG: first candidate is the planted name, the
    // retry must land on the next name instead.
    int calls = 0;
    TempNameRng seq = [&]() { return (calls++ == 0) ? planted_bytes : next_bytes; };
    auto t = create_unique_temp(dir, "pfx_", ".bin", seq);
    ASSERT_TRUE(t.has_value());
    EXPECT_EQ(t->path, dir / ("pfx_" + hex_of(next_bytes) + ".bin"));
    std::ifstream f(planted);
    std::string body((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    EXPECT_EQ(body, "precious") << "the pre-planted file was truncated or followed";
    std::filesystem::remove_all(dir);
}

TEST(TempFile, SiblingLandsNextToDestination) {
    auto dir = fresh_dir("sibling");
    auto dest = dir / "movie.mkv";
    auto t = create_unique_temp_sibling(dest, ".tvt_tmp.");
    ASSERT_TRUE(t.has_value());
    EXPECT_EQ(t->path.parent_path(), dir);
    EXPECT_TRUE(t->path.filename().string().starts_with("movie.mkv.tvt_tmp."));
    std::filesystem::remove_all(dir);
}

TEST(TempFile, UnwritableLocationFailsCleanly) {
    auto missing = std::filesystem::temp_directory_path() / "tv_test_tempfile_no_such_dir_xyz";
    std::filesystem::remove_all(missing);
    auto t = create_unique_temp(missing, "nope_");
    EXPECT_FALSE(t.has_value());
    EXPECT_FALSE(std::filesystem::exists(missing));
}

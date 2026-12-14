#pragma once
// F-7: safe temporary-file creation.
//
// Replaces the tree's predictable C rand() temp names (default seed,
// process-wide sequence) written through truncating ofstreams — a
// pre-planted symlink at a guessed path was followed, and permissions
// were whatever the umask allowed. Files created here are:
//   * named with 64 bits from the CSPRNG (OpenSSL RAND_bytes),
//   * created with O_CREAT|O_EXCL|O_NOFOLLOW at mode 0600 (POSIX), so
//     a pre-planted file or symlink at the candidate name is never
//     truncated or followed — creation retries with a fresh name,
//   * returned with an open std::ofstream ready for writing.
// Callers keep their existing cleanup (std::filesystem::remove) and
// error handling; a nullopt return takes the same path as an ofstream
// failure does today.
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string_view>

namespace tv {

struct UniqueTempFile {
    std::filesystem::path path;
    std::ofstream stream;
};

// Test seam: the name entropy source is injectable so a test can force
// collisions deterministically.
using TempNameRng = std::function<std::array<uint8_t, 8>()>;

std::optional<UniqueTempFile> create_unique_temp(const std::filesystem::path& dir,
                                                 std::string_view prefix,
                                                 std::string_view suffix,
                                                 const TempNameRng& rng);
std::optional<UniqueTempFile> create_unique_temp(const std::filesystem::path& dir,
                                                 std::string_view prefix,
                                                 std::string_view suffix = "");

// Same, in the directory of `final_path`, named
// final_path.filename() + infix + <rng> — for temps that must live
// next to their destination so the final rename stays on one
// filesystem (the pull temp).
std::optional<UniqueTempFile> create_unique_temp_sibling(const std::filesystem::path& final_path,
                                                         std::string_view infix);

} // namespace tv

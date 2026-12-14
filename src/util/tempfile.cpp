#include "tempfile.hpp"

#include <cstdio>
#include <openssl/rand.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#else
#include <fcntl.h>
#include <io.h>
#endif

namespace tv {

namespace {

std::array<uint8_t, 8> csprng_name_bytes() {
    std::array<uint8_t, 8> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        // RAND_bytes failure is not expected on any supported platform;
        // fall back to zero entropy — O_EXCL still protects against
        // truncation, and the retry loop below will simply exhaust.
        bytes.fill(0);
    }
    return bytes;
}

std::string hex8(const std::array<uint8_t, 8>& bytes) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%02x%02x%02x%02x%02x%02x%02x%02x",
                  bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7]);
    return std::string(buf, 16);
}

} // namespace

std::optional<UniqueTempFile> create_unique_temp(const std::filesystem::path& dir,
                                                 std::string_view prefix,
                                                 std::string_view suffix,
                                                 const TempNameRng& rng) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        auto candidate = dir / (std::string(prefix) + hex8(rng()) + std::string(suffix));
#ifndef _WIN32
        int fd = ::open(candidate.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return std::nullopt;
        }
        ::close(fd);
#else
        // Windows: _O_EXCL gives the same create-or-fail semantics; the
        // 0600 POSIX mode has no direct equivalent (ACLs govern), which
        // is the documented limitation — supported targets are POSIX.
        int fd = ::_open(candidate.string().c_str(), _O_WRONLY | _O_CREAT | _O_EXCL, _S_IREAD | _S_IWRITE);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return std::nullopt;
        }
        ::_close(fd);
#endif
        std::ofstream stream(candidate, std::ios::binary | std::ios::trunc);
        if (!stream) {
            std::error_code ec;
            std::filesystem::remove(candidate, ec);
            return std::nullopt;
        }
        return UniqueTempFile{candidate, std::move(stream)};
    }
    return std::nullopt;
}

std::optional<UniqueTempFile> create_unique_temp(const std::filesystem::path& dir,
                                                 std::string_view prefix,
                                                 std::string_view suffix) {
    return create_unique_temp(dir, prefix, suffix, TempNameRng{&csprng_name_bytes});
}

std::optional<UniqueTempFile> create_unique_temp_sibling(const std::filesystem::path& final_path,
                                                         std::string_view infix) {
    auto dir = final_path.parent_path();
    if (dir.empty()) dir = ".";
    auto prefix = final_path.filename().string() + std::string(infix);
    return create_unique_temp(dir, prefix, "");
}

} // namespace tv

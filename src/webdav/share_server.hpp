#pragma once

#include <string>
#include <memory>
#include <cstdint>
#include <chrono>
#include <functional>

namespace tv {

class TeleVault;

namespace detail {
// F-11: share-token generation with an injectable RNG (the F-7 seam
// pattern) so the failure branch is unit-testable. Returns
// 2*entropy_bytes lowercase hex chars, or an EMPTY string when the
// RNG fails — callers must treat empty as fatal, never substitute a
// fallback token.
std::string generate_share_token(
    size_t entropy_bytes,
    const std::function<int(unsigned char*, int)>& rand_bytes);
}  // namespace detail

struct ShareOptions {
    std::string remote_path;
    std::string host{"127.0.0.1"};  // F-11: loopback by default
    uint16_t port{8080};
    std::string pin;
    std::chrono::seconds expires_in{3600}; // default 1 hour (0 = no expiry)
    std::string token;                     // if empty, auto-generated
    std::string password;                  // vault decryption password (required for encrypted files)
};

class ShareServer {
public:
    explicit ShareServer(TeleVault& vault);
    ~ShareServer();

    ShareServer(const ShareServer&) = delete;
    ShareServer& operator=(const ShareServer&) = delete;

    /// Start sharing server. If blocking is true, runs until stop() or SIGINT.
    bool start(const ShareOptions& opts, bool blocking = false);
    void stop();

    [[nodiscard]] bool is_running() const noexcept;
    [[nodiscard]] uint16_t port() const noexcept;
    [[nodiscard]] std::string share_url() const;
    [[nodiscard]] std::string token() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace tv

#include "share_server.hpp"
#include "../core/vault.hpp"
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <spdlog/spdlog.h>
#include <openssl/rand.h>
#include <thread>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <regex>
#include <filesystem>
#include <algorithm>
#include <vector>
#include <iomanip>
#include <sstream>
#ifndef _WIN32
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#endif

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = boost::asio::ip::tcp;

namespace tv {

namespace {

// F-11: constant-time equality for PIN comparison. Length is checked
// first (a PIN's length is not the secret); the byte loop accumulates
// XOR differences without early exit.
bool secure_equal(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

// Extract one cookie value from a Cookie header ("a=1; tv_pin=xyz").
std::string get_cookie_value(std::string_view header, std::string_view name) {
    size_t pos = 0;
    while (pos < header.size()) {
        auto end = header.find(';', pos);
        if (end == std::string_view::npos) end = header.size();
        auto pair = header.substr(pos, end - pos);
        auto eq = pair.find('=');
        if (eq != std::string_view::npos) {
            auto key = pair.substr(0, eq);
            size_t b = key.find_first_not_of(" \t");
            size_t e = key.find_last_not_of(" \t");
            if (b != std::string_view::npos && key.substr(b, e - b + 1) == name) {
                return std::string(pair.substr(eq + 1));
            }
        }
        pos = end + 1;
    }
    return "";
}

// Extract one field from an application/x-www-form-urlencoded body.
std::string get_form_field(std::string_view body, std::string_view key) {
    std::string needle = std::string(key) + "=";
    size_t pos = 0;
    while (pos < body.size()) {
        auto end = body.find('&', pos);
        if (end == std::string_view::npos) end = body.size();
        auto pair = body.substr(pos, end - pos);
        if (pair.starts_with(needle)) return std::string(pair.substr(needle.size()));
        pos = end + 1;
    }
    return "";
}

} // namespace

namespace detail {

std::string generate_share_token(
    size_t entropy_bytes,
    const std::function<int(unsigned char*, int)>& rand_bytes) {
    std::vector<unsigned char> buf(entropy_bytes);
    if (rand_bytes(buf.data(), static_cast<int>(buf.size())) != 1) {
        return "";  // F-11: never substitute a constant fallback token
    }
    std::ostringstream oss;
    for (auto b : buf) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    }
    return oss.str();
}

} // namespace detail

namespace {

std::string guess_mime(const std::string& path) {
    auto ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    if (ext == ".mp4") return "video/mp4";
    if (ext == ".mkv") return "video/x-matroska";
    if (ext == ".webm") return "video/webm";
    if (ext == ".avi") return "video/x-msvideo";
    if (ext == ".mov") return "video/quicktime";
    if (ext == ".mp3") return "audio/mpeg";
    if (ext == ".flac") return "audio/flac";
    if (ext == ".wav") return "audio/wav";
    if (ext == ".ogg") return "audio/ogg";
    if (ext == ".m4a") return "audio/mp4";
    if (ext == ".pdf") return "application/pdf";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".png") return "image/png";
    if (ext == ".gif") return "image/gif";
    if (ext == ".txt" || ext == ".md") return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

std::string format_size_human(uint64_t bytes) {
    constexpr double KIB = 1024.0;
    constexpr double MIB = KIB * 1024.0;
    constexpr double GIB = MIB * 1024.0;
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    if (bytes >= GIB) ss << (bytes / GIB) << " GiB";
    else if (bytes >= MIB) ss << (bytes / MIB) << " MiB";
    else if (bytes >= KIB) ss << (bytes / KIB) << " KiB";
    else ss << bytes << " B";
    return ss.str();
}

} // namespace

class ShareServer::Impl {
public:
    TeleVault& vault;
    ShareOptions opts_;
    std::string token_;
    std::chrono::steady_clock::time_point start_time_;
    std::atomic<bool> running_{false};
    std::unique_ptr<std::thread> thread_;
    net::io_context ioc_{1};
    std::unique_ptr<tcp::acceptor> acceptor_;

    explicit Impl(TeleVault& v) : vault(v) {}

    ~Impl() {
        stop();
    }

    bool start(const ShareOptions& opts, bool blocking) {
        if (running_) return true;
        opts_ = opts;
        if (opts_.token.empty()) {
            // F-11: 32 bytes of CSPRNG entropy (64 hex chars). An RNG
            // failure is fatal — the old code silently fell back to a
            // constant token, which made the "capability" URL public.
            token_ = detail::generate_share_token(32, ::RAND_bytes);
            if (token_.empty()) {
                spdlog::error("ShareServer: secure random generation failed; refusing to start");
                return false;
            }
        } else {
            token_ = opts_.token;
        }
        start_time_ = std::chrono::steady_clock::now();

        try {
            auto const address = net::ip::make_address(opts_.host);
            // Open, set SO_REUSEADDR, then bind — in that order. The
            // previous code bound inside the acceptor constructor and
            // set the option afterwards, too late for a listener whose
            // port still had TIME_WAIT sockets from a previous run
            // (found by the F-11 suite re-binding a just-used port).
            acceptor_ = std::make_unique<tcp::acceptor>(ioc_);
            acceptor_->open(address.is_v6() ? tcp::v6() : tcp::v4());
            acceptor_->set_option(net::socket_base::reuse_address(true));
            acceptor_->bind(tcp::endpoint{address, opts_.port});
            acceptor_->listen(net::socket_base::max_listen_connections);
        } catch (const std::exception& e) {
            spdlog::error("ShareServer failed to bind {}:{}: {}", opts_.host, opts_.port, e.what());
            return false;
        }

        running_ = true;
        spdlog::info("TeleVault Ephemeral Share started on {}", share_url());

        if (blocking) {
            run_loop();
            return true;
        } else {
            thread_ = std::make_unique<std::thread>([this] { run_loop(); });
            return true;
        }
    }

    void stop() {
        if (!running_) return;
        running_ = false;

        // Wake the blocking accept() in run_loop with a throwaway
        // self-connection: closing the acceptor from another thread
        // does not interrupt a synchronous accept already in flight,
        // so without this the join below hangs forever (found by the
        // F-11 suite — the first non-blocking start/stop exercise of
        // this server; the CLI's blocking path exits via SIGINT and
        // never hit it). The woken iteration sees running_ == false
        // and performs the socket shutdown on the accept thread
        // itself (see run_loop/shutdown_sockets), then exits.
        //
        // Finding 2, shape (b): the wake-up is a RAW socket that never
        // registers with the io_context. The previous form constructed
        // a tcp::socket on ioc_ from this (non-accept) thread — a
        // reactor registration racing the accept thread's own reactor
        // work, one arm of the teardown heap corruption.
        wake_accept_loop();

        if (thread_ && thread_->joinable()) {
            thread_->join();
        }
        thread_.reset();

        // Drain detached connection handlers before returning, so the
        // Impl (destroyed after stop()) is never freed under a live
        // handler.
        //
        // Finding 2, shape (c): this wait is UNBOUNDED — the previous
        // 2 s bound let ~Impl proceed under a live handler, the other
        // arm of the corruption. The bound is safe to remove because
        // the accept thread's shutdown path has force-closed every
        // live handler socket before the join above returned: a
        // handler blocked in socket I/O has already errored out; a
        // handler inside a vault read finishes that ONE read (the
        // Telegram client's waits are finite — 10-300 s by call site
        // in src/telegram/client.cpp — and serve_file_content writes
        // to the socket after every read), so its next write fails on
        // the closed socket and it exits. No handler path loops
        // without reaching a socket operation, and the PIN-throttle
        // mutex is never held across I/O. Every handler therefore
        // terminates, and this wait ends.
        while (active_handlers_.load() > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    // Raw-socket wake-up for the blocking accept(): connects to the
    // listener and closes, constructing no Asio object, so nothing
    // registers with the io_context from the calling thread.
    void wake_accept_loop() {
        const std::string wake_host =
            (opts_.host == "0.0.0.0" || opts_.host.empty()) ? "127.0.0.1" : opts_.host;
#ifndef _WIN32
        const bool v6 = wake_host.find(':') != std::string::npos;
        const int fd = ::socket(v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return;
        if (v6) {
            sockaddr_in6 addr{};
            addr.sin6_family = AF_INET6;
            addr.sin6_port = htons(opts_.port);
            if (::inet_pton(AF_INET6, wake_host.c_str(), &addr.sin6_addr) == 1) {
                (void)::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            }
        } else {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(opts_.port);
            if (::inet_pton(AF_INET, wake_host.c_str(), &addr.sin_addr) == 1) {
                (void)::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            }
        }
        ::close(fd);
#else
        const bool v6 = wake_host.find(':') != std::string::npos;
        const SOCKET fd = ::socket(v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
        if (fd == INVALID_SOCKET) return;
        if (v6) {
            sockaddr_in6 addr{};
            addr.sin6_family = AF_INET6;
            addr.sin6_port = htons(opts_.port);
            if (::InetPtonA(AF_INET6, wake_host.c_str(), &addr.sin6_addr) == 1) {
                (void)::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            }
        } else {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(opts_.port);
            if (::InetPtonA(AF_INET, wake_host.c_str(), &addr.sin_addr) == 1) {
                (void)::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            }
        }
        ::closesocket(fd);
#endif
    }

    [[nodiscard]] std::string share_url() const {
        std::string host_str = (opts_.host == "0.0.0.0") ? "127.0.0.1" : opts_.host;
        return "http://" + host_str + ":" + std::to_string(opts_.port) + "/s/" + token_;
    }

    void run_loop() {
        while (running_) {
            // Finding 2, shape (b): finished handlers never close
            // their own sockets; they queue them in retire_ and this
            // loop — the accept thread, the only thread that touches
            // reactor lifecycle — closes them.
            drain_retirements();
            tcp::socket socket{ioc_};
            beast::error_code ec;
            acceptor_->accept(socket, ec);
            if (ec) {
                if (ec == net::error::operation_aborted) break;
                continue;
            }
            if (!running_) break; // the wake-up connection: not served

            auto shared = std::make_shared<tcp::socket>(std::move(socket));
            {
                std::lock_guard lock(sockets_mu_);
                live_sockets_.push_back(shared);
            }
            std::thread([this, s = std::move(shared)]() mutable {
                handle_connection(s);
            }).detach();
        }
        shutdown_sockets();
    }

    // Accept thread only: close every socket the handlers have
    // retired, and drop it from the live set.
    void drain_retirements() {
        std::vector<std::shared_ptr<tcp::socket>> done;
        {
            std::lock_guard lock(sockets_mu_);
            done.swap(retire_);
            for (const auto& sp : done) {
                auto it = std::find(live_sockets_.begin(), live_sockets_.end(), sp);
                if (it != live_sockets_.end()) live_sockets_.erase(it);
            }
        }
        beast::error_code ec;
        for (const auto& sp : done) {
            sp->shutdown(tcp::socket::shutdown_both, ec);
            sp->close(ec);
        }
    }

    // Accept thread only, as run_loop exits (Finding 2, shapes b+c):
    // the acceptor is closed by the thread that owns it, retirements
    // are drained, and every live handler socket is force-closed
    // HERE — which is what makes stop()'s unbounded drain wait safe:
    // each handler's pending or next socket operation errors out, so
    // every handler terminates and the wait ends.
    void shutdown_sockets() {
        beast::error_code ec;
        if (acceptor_) {
            acceptor_->close(ec);
        }
        drain_retirements();
        std::vector<std::shared_ptr<tcp::socket>> live;
        {
            std::lock_guard lock(sockets_mu_);
            live.swap(live_sockets_);
        }
        for (const auto& sp : live) {
            sp->shutdown(tcp::socket::shutdown_both, ec);
            sp->close(ec);
        }
    }

    // Finding 2, shape (b): handler sockets are held as shared_ptrs
    // in these accept-thread-managed lists. A handler queues its
    // finished socket in retire_ (RetireGuard) instead of closing or
    // destroying it on its own thread; only the accept thread closes
    // sockets. A socket retired after the accept loop's final drain
    // is destroyed — already closed or peer-dead — at ~Impl, when no
    // other thread is alive.
    std::mutex sockets_mu_;
    std::vector<std::shared_ptr<tcp::socket>> live_sockets_;
    std::vector<std::shared_ptr<tcp::socket>> retire_;

    // Detached per-connection threads capture this Impl; stop() must
    // not let the Impl be destroyed under a live handler (found by
    // the F-11 suite: the stop() wake-up connection's own handler
    // raced teardown into a double free). Counted here, drained in
    // stop().
    std::atomic<int> active_handlers_{0};
    struct HandlerGuard {
        std::atomic<int>& n;
        explicit HandlerGuard(std::atomic<int>& c) : n(c) { n.fetch_add(1); }
        ~HandlerGuard() { n.fetch_sub(1); }
    };

    // Finding 2, shape (b): on handler exit the socket is queued for
    // the accept thread to close — never closed or destroyed here.
    // Declared after HandlerGuard in handle_connection, so it is
    // destroyed BEFORE the count drops: active_handlers_ == 0 implies
    // every finished socket is already retired or force-closed.
    struct RetireGuard {
        std::mutex& mu;
        std::vector<std::shared_ptr<tcp::socket>>& retire;
        std::shared_ptr<tcp::socket> socket;
        RetireGuard(std::mutex& m, std::vector<std::shared_ptr<tcp::socket>>& r,
                    std::shared_ptr<tcp::socket> s)
            : mu(m), retire(r), socket(std::move(s)) {}
        ~RetireGuard() {
            std::lock_guard lock(mu);
            retire.push_back(std::move(socket));
        }
    };

    void handle_connection(std::shared_ptr<tcp::socket> shared_socket) {
        HandlerGuard guard(active_handlers_);
        RetireGuard retire(sockets_mu_, retire_, shared_socket);
        tcp::socket& socket = *shared_socket;
        beast::error_code ec;
        beast::flat_buffer buffer;
        http::request<http::string_body> req;

        http::read(socket, buffer, req, ec);
        if (ec) return;

        std::string remote_ip;
        try {
            remote_ip = socket.remote_endpoint().address().to_string();
        } catch (...) {
            remote_ip = "unknown";
        }

        try {
            serve_connection(socket, req, remote_ip);
        } catch (const std::exception& e) {
            // Never let request errors escape the detached thread as an
            // uncaught exception (std::terminate aborts the server).
            spdlog::error("Share request failed: {}", e.what());
            try {
                http::response<http::string_body> res{http::status::internal_server_error, req.version()};
                res.set(http::field::content_type, "text/plain");
                res.body() = std::string("Share failed: ") + e.what();
                res.prepare_payload();
                http::write(socket, res, ec);
            } catch (...) {}
        }
    }

    // Parses decimal byte counts from Range headers without throwing on
    // overflow/garbage (std::stoull throws out_of_range/invalid_argument).
    static bool parse_range_num(const std::string& s, uint64_t& out) {
        if (s.empty() || s.size() > 19) return false;
        for (char c : s) {
            if (c < '0' || c > '9') return false;
        }
        try {
            out = std::stoull(s);
            return true;
        } catch (...) {
            return false;
        }
    }

    // F-11 / Auditor R-5: at most 5 failed PIN attempts per source
    // address within a minute; beyond that the address is refused
    // (429) for at least 60 s. Failures are logged with source and
    // count — never with the attempted PIN value.
    struct PinThrottle {
        std::mutex m;
        std::map<std::string, std::deque<std::chrono::steady_clock::time_point>> failures;
        std::map<std::string, std::chrono::steady_clock::time_point> locked_until;
    };
    PinThrottle throttle_;

    bool pin_locked_out(const std::string& ip) {
        std::lock_guard lock(throttle_.m);
        auto it = throttle_.locked_until.find(ip);
        return it != throttle_.locked_until.end() &&
               std::chrono::steady_clock::now() < it->second;
    }

    void record_pin_failure(const std::string& ip) {
        auto now = std::chrono::steady_clock::now();
        std::lock_guard lock(throttle_.m);
        auto& dq = throttle_.failures[ip];
        while (!dq.empty() && now - dq.front() > std::chrono::seconds(60)) dq.pop_front();
        dq.push_back(now);
        spdlog::warn("ShareServer: failed PIN attempt from {} ({} in the last minute)",
                     ip, dq.size());
        if (dq.size() >= 5) {
            throttle_.locked_until[ip] = now + std::chrono::seconds(60);
            spdlog::warn("ShareServer: {} locked out for 60s after repeated PIN failures", ip);
        }
    }

    void serve_connection(tcp::socket& socket, const http::request<http::string_body>& req,
                          const std::string& remote_ip) {
        beast::error_code ec;

        if (opts_.expires_in.count() > 0) {
            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - start_time_);
            if (elapsed >= opts_.expires_in) {
                http::response<http::string_body> res{http::status::gone, req.version()};
                res.set(http::field::content_type, "text/html");
                res.body() = "<html><body style='font-family:sans-serif;text-align:center;padding:50px;background:#121214;color:#eee;'>"
                             "<h1>Link Expired</h1><p>This TeleVault ephemeral share link has expired.</p></body></html>";
                res.prepare_payload();
                http::write(socket, res, ec);
                return;
            }
        }

        std::string target(req.target());
        std::string path_prefix = "/s/" + token_;

        if (!target.starts_with(path_prefix)) {
            http::response<http::string_body> res{http::status::not_found, req.version()};
            res.set(http::field::content_type, "text/plain");
            res.body() = "404 Not Found";
            res.prepare_payload();
            http::write(socket, res, ec);
            return;
        }

        std::string subpath = target.substr(path_prefix.size());
        auto qpos = subpath.find('?');
        if (qpos != std::string::npos) {
            subpath = subpath.substr(0, qpos);
        }

        if (!opts_.pin.empty()) {
            if (pin_locked_out(remote_ip)) {
                http::response<http::string_body> res{http::status::too_many_requests, req.version()};
                res.set(http::field::content_type, "text/plain");
                res.body() = "429 Too Many Requests: too many failed PIN attempts; try again later";
                res.prepare_payload();
                http::write(socket, res, ec);
                return;
            }

            // F-11: the PIN is accepted via the X-Pin header, the
            // tv_pin cookie (set by the form POST below), or the form
            // POST itself — never via a ?pin= query parameter, which
            // leaked it into browser history and server logs.
            std::string presented;
            bool has_presented = false;
            auto pin_hdr = req.find("X-Pin");
            if (pin_hdr != req.end()) {
                presented = std::string(pin_hdr->value());
                has_presented = true;
            }
            if (!has_presented) {
                auto cookie_hdr = req.find(http::field::cookie);
                if (cookie_hdr != req.end()) {
                    auto v = get_cookie_value(std::string(cookie_hdr->value()), "tv_pin");
                    if (!v.empty()) {
                        presented = v;
                        has_presented = true;
                    }
                }
            }
            const bool is_post = req.method() == http::verb::post;
            if (!has_presented && is_post) {
                auto v = get_form_field(req.body(), "pin");
                if (!v.empty()) {
                    presented = v;
                    has_presented = true;
                }
            }

            if (has_presented && secure_equal(presented, opts_.pin)) {
                if (is_post) {
                    // Browser flow: set the cookie and redirect to the
                    // clean URL — the PIN never appears in an address
                    // bar, history entry, or access log.
                    http::response<http::string_body> res{http::status::found, req.version()};
                    res.set(http::field::location,
                            path_prefix + (subpath.empty() ? std::string("/") : subpath));
                    res.set(http::field::set_cookie,
                            "tv_pin=" + opts_.pin +
                                "; HttpOnly; SameSite=Strict; Path=" + path_prefix + "/");
                    res.prepare_payload();
                    http::write(socket, res, ec);
                    return;
                }
                // Header/cookie auth: fall through to the content.
            } else {
                if (has_presented) record_pin_failure(remote_ip);
                http::response<http::string_body> res{http::status::ok, req.version()};
                res.set(http::field::content_type, "text/html; charset=utf-8");
                res.body() = R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8"><meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Protected Vault Share</title>
<style>
  body { background: #0d1117; color: #c9d1d9; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; display: flex; align-items: center; justify-content: center; height: 100vh; margin: 0; }
  .box { background: #161b22; border: 1px solid #30363d; border-radius: 12px; padding: 32px; width: 340px; box-shadow: 0 8px 24px rgba(0,0,0,0.5); text-align: center; }
  h2 { margin-top: 0; color: #58a6ff; font-size: 20px; }
  p { font-size: 14px; color: #8b949e; margin-bottom: 20px; }
  input[type="password"] { width: 100%; box-sizing: border-box; padding: 10px; border-radius: 6px; border: 1px solid #30363d; background: #0d1117; color: #fff; font-size: 16px; margin-bottom: 16px; text-align: center; letter-spacing: 4px; }
  button { width: 100%; padding: 10px; background: #238636; border: none; border-radius: 6px; color: #fff; font-size: 15px; font-weight: 600; cursor: pointer; }
  button:hover { background: #2ea043; }
</style>
</head>
<body>
<div class="box">
  <h2>🔒 Protected Share</h2>
  <p>Please enter the security PIN to unlock this file.</p>
  <form method="POST">
    <input type="password" name="pin" placeholder="••••" autofocus required autocomplete="off" />
    <button type="submit">Unlock & View</button>
  </form>
</div>
</body>
</html>)";
                res.prepare_payload();
                http::write(socket, res, ec);
                return;
            }
        }

        auto file_info = vault.get_file_info(opts_.remote_path);
        if (!file_info) {
            http::response<http::string_body> res{http::status::not_found, req.version()};
            res.set(http::field::content_type, "text/plain");
            res.body() = "404 Not Found: File not found in vault: " + opts_.remote_path;
            res.prepare_payload();
            http::write(socket, res, ec);
            return;
        }

        if (subpath == "/download" || subpath == "/raw" || subpath == "/stream") {
            serve_file_content(socket, req, *file_info, subpath == "/download");
            return;
        }

        std::string mime = guess_mime(file_info->name);
        bool is_video = mime.starts_with("video/");
        bool is_audio = mime.starts_with("audio/");
        // F-11: generated links carry no PIN — the browser authenticates
        // with the tv_pin cookie set by the form POST; API clients use
        // the X-Pin header.
        const std::string pin_suffix;

        std::string time_remaining_str = "No expiry";
        if (opts_.expires_in.count() > 0) {
            auto now = std::chrono::steady_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - start_time_);
            auto remaining = opts_.expires_in - elapsed;
            if (remaining.count() > 0) {
                long mins = remaining.count() / 60;
                long secs = remaining.count() % 60;
                time_remaining_str = std::to_string(mins) + "m " + std::to_string(secs) + "s";
            }
        }

        std::ostringstream html;
        html << "<!DOCTYPE html><html lang='en'><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
        html << "<title>" << file_info->name << " - TeleVault Share</title>";
        html << R"(<style>
body { background: #0d1117; color: #c9d1d9; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; margin: 0; padding: 40px 20px; display: flex; flex-direction: column; align-items: center; }
.card { background: #161b22; border: 1px solid #30363d; border-radius: 12px; padding: 32px; max-width: 650px; width: 100%; box-shadow: 0 8px 24px rgba(0,0,0,0.5); }
.header { display: flex; align-items: center; gap: 12px; margin-bottom: 24px; border-bottom: 1px solid #21262d; padding-bottom: 16px; }
.icon { font-size: 32px; }
.title { font-size: 18px; font-weight: 600; color: #f0f6fc; word-break: break-all; }
.meta { font-size: 13px; color: #8b949e; display: flex; gap: 16px; margin-bottom: 24px; }
.player { width: 100%; border-radius: 8px; margin-bottom: 24px; background: #000; }
.actions { display: flex; gap: 12px; }
.btn { display: inline-flex; align-items: center; justify-content: center; padding: 12px 24px; border-radius: 6px; font-size: 15px; font-weight: 600; text-decoration: none; cursor: pointer; }
.btn-primary { background: #238636; color: #fff; border: 1px solid #2ea043; flex: 1; }
.btn-primary:hover { background: #2ea043; }
.btn-secondary { background: #21262d; color: #c9d1d9; border: 1px solid #30363d; }
.btn-secondary:hover { background: #30363d; }
</style></head><body>)";

        html << "<div class='card'>";
        html << "<div class='header'><span class='icon'>" << (is_video ? "🎬" : (is_audio ? "🎵" : "📄")) << "</span>";
        html << "<div><div class='title'>" << file_info->name << "</div>";
        html << "<div class='meta'><span>📦 " << format_size_human(file_info->size) << "</span>";
        html << "<span>⏳ " << time_remaining_str << "</span></div></div></div>";

        if (is_video) {
            html << "<video class='player' controls preload='metadata' src='" << path_prefix << "/stream" << pin_suffix << "'></video>";
        } else if (is_audio) {
            html << "<audio class='player' controls preload='metadata' src='" << path_prefix << "/stream" << pin_suffix << "'></audio>";
        }

        html << "<div class='actions'>";
        html << "<a class='btn btn-primary' href='" << path_prefix << "/download" << pin_suffix << "'>⬇️ Download File</a>";
        html << "<a class='btn btn-secondary' href='" << path_prefix << "/raw" << pin_suffix << "'>View Raw</a>";
        html << "</div></div></body></html>";

        http::response<http::string_body> res{http::status::ok, req.version()};
        res.set(http::field::content_type, "text/html; charset=utf-8");
        res.body() = html.str();
        res.prepare_payload();
        http::write(socket, res, ec);
    }

    void range_unsatisfiable(tcp::socket& socket,
                             const http::request<http::string_body>& req,
                             uint64_t total_size) {
        beast::error_code ec;
        http::response<http::string_body> res{http::status::range_not_satisfiable, req.version()};
        res.set(http::field::content_range, "bytes */" + std::to_string(total_size));
        res.prepare_payload();
        http::write(socket, res, ec);
    }

    void serve_file_content(tcp::socket& socket, const http::request<http::string_body>& req, const FileMetadata& file_info, bool download_attachment) {
        beast::error_code ec;
        uint64_t total_size = file_info.size;
        std::string mime = guess_mime(file_info.name);
        VaultOptions vopts;
        vopts.password = opts_.password;

        auto range_it = req.find(http::field::range);
        if (range_it != req.end()) {
            std::string range_val(range_it->value());
            std::regex range_regex(R"(bytes=(\d*)-(\d*))");
            std::smatch match;

            if (std::regex_search(range_val, match, range_regex)) {
                uint64_t start = 0;
                uint64_t end = (total_size > 0) ? total_size - 1 : 0;

                if (!match[1].str().empty() && !parse_range_num(match[1].str(), start)) {
                    return range_unsatisfiable(socket, req, total_size);
                }
                if (!match[2].str().empty() && !parse_range_num(match[2].str(), end)) {
                    return range_unsatisfiable(socket, req, total_size);
                }
                end = std::min(end, (total_size > 0) ? total_size - 1 : 0);

                if (start > end || start >= total_size) {
                    return range_unsatisfiable(socket, req, total_size);
                }

                uint64_t length = end - start + 1;
                constexpr uint64_t MAX_CHUNK = 8 * 1024 * 1024; // 8MB limit
                if (length > MAX_CHUNK) {
                    length = MAX_CHUNK;
                    end = start + length - 1;
                }

                // NOTE: read_byte_range takes (path, start_byte, END_byte).
                auto chunk_res = vault.read_byte_range(opts_.remote_path, start, end, vopts);
                if (!chunk_res) {
                    http::response<http::string_body> res{http::status::internal_server_error, req.version()};
                    res.body() = "Failed to read byte range from vault";
                    res.prepare_payload();
                    http::write(socket, res, ec);
                    return;
                }

                http::response<http::vector_body<uint8_t>> res{http::status::partial_content, req.version()};
                res.set(http::field::content_type, mime);
                res.set(http::field::accept_ranges, "bytes");
                res.set(http::field::content_range, "bytes " + std::to_string(start) + "-" + std::to_string(end) + "/" + std::to_string(total_size));
                if (download_attachment) {
                    res.set(http::field::content_disposition, "attachment; filename="" + file_info.name + """);
                }
                res.body() = std::move(*chunk_res);
                res.prepare_payload();
                http::write(socket, res, ec);
                return;
            }
        }

        if (total_size <= 16 * 1024 * 1024) {
            auto chunk_res = total_size > 0
                ? vault.read_byte_range(opts_.remote_path, 0, total_size - 1, vopts)
                : std::optional<std::vector<uint8_t>>(std::vector<uint8_t>{});
            if (chunk_res) {
                http::response<http::vector_body<uint8_t>> res{http::status::ok, req.version()};
                res.set(http::field::content_type, mime);
                res.set(http::field::accept_ranges, "bytes");
                if (download_attachment) {
                    res.set(http::field::content_disposition, "attachment; filename="" + file_info.name + """);
                }
                res.body() = std::move(*chunk_res);
                res.prepare_payload();
                http::write(socket, res, ec);
                return;
            }
        }

        uint64_t chunk_len = std::min(total_size, static_cast<uint64_t>(8 * 1024 * 1024));
        auto chunk_res = chunk_len > 0
            ? vault.read_byte_range(opts_.remote_path, 0, chunk_len - 1, vopts)
            : std::optional<std::vector<uint8_t>>(std::vector<uint8_t>{});
        if (!chunk_res) {
            http::response<http::string_body> res{http::status::internal_server_error, req.version()};
            res.body() = "Failed to read file from vault";
            res.prepare_payload();
            http::write(socket, res, ec);
            return;
        }

        http::response<http::vector_body<uint8_t>> res{http::status::ok, req.version()};
        res.set(http::field::content_type, mime);
        res.set(http::field::accept_ranges, "bytes");
        if (download_attachment) {
            res.set(http::field::content_disposition, "attachment; filename="" + file_info.name + """);
        }
        res.body() = std::move(*chunk_res);
        res.prepare_payload();
        http::write(socket, res, ec);
    }
};

ShareServer::ShareServer(TeleVault& vault) : impl_(std::make_unique<Impl>(vault)) {}
ShareServer::~ShareServer() = default;

bool ShareServer::start(const ShareOptions& opts, bool blocking) {
    return impl_->start(opts, blocking);
}

void ShareServer::stop() {
    impl_->stop();
}

bool ShareServer::is_running() const noexcept {
    return impl_->running_;
}

uint16_t ShareServer::port() const noexcept {
    return impl_->opts_.port;
}

std::string ShareServer::share_url() const {
    return impl_->share_url();
}

std::string ShareServer::token() const {
    return impl_->token_;
}

} // namespace tv

// F-11 regression suite: ShareServer minimum set.
//   (i)   default bind is loopback (ShareOptions + the token rules)
//   (ii)  PIN is never accepted from a ?pin= query parameter and
//         generated pages contain no "?pin=" string
//   (iii) form POST with the correct PIN -> 302 + tv_pin cookie;
//         subsequent cookie/header requests reach the file bytes
//   (iv)  Auditor R-5: 5 failed PIN attempts per source address in a
//         minute, then 429 for the lockout window
//   (v)   generated token: 64 hex chars (32 bytes), unique per start,
//         and the RNG-failure branch yields empty (start would
//         refuse) via the injectable-RNG seam
// HTTP is plain POSIX sockets against 127.0.0.1 — no external network.

#include <gtest/gtest.h>

#include "../src/core/vault.hpp"
#include "../src/telegram/transport.hpp"
#include "../src/util/config.hpp"
#include "../src/webdav/share_server.hpp"
#include "fake_transport.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/rand.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using tv::test::FakeTransport;

namespace {

struct HttpResult {
    int status = 0;
    std::string headers;
    std::string body;
    std::string header(const std::string& name) const {
        auto pos = headers.find("\r\n" + name + ":");
        if (pos == std::string::npos && !headers.starts_with(name + ":")) return "";
        size_t start = (pos == std::string::npos) ? name.size() + 1 : pos + name.size() + 3;
        auto end = headers.find("\r\n", start);
        return headers.substr(start, end - start);
    }
};

HttpResult http_request(uint16_t port, const std::string& method, const std::string& path,
                        const std::vector<std::pair<std::string, std::string>>& headers = {},
                        const std::string& body = "") {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    EXPECT_GE(fd, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    EXPECT_EQ(::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);
    std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n";
    for (auto& [k, v] : headers) req += k + ": " + v + "\r\n";
    if (!body.empty() || method == "POST") {
        req += "Content-Type: application/x-www-form-urlencoded\r\n";
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n" + body;
    ::send(fd, req.data(), req.size(), 0);
    std::string raw;
    char buf[8192];
    ssize_t n;
    struct timeval tv_{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv_, sizeof(tv_));
    while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) raw.append(buf, static_cast<size_t>(n));
    ::close(fd);
    HttpResult out;
    auto sp = raw.find(' ');
    if (sp != std::string::npos) out.status = std::stoi(raw.substr(sp + 1, 3));
    auto split = raw.find("\r\n\r\n");
    if (split != std::string::npos) {
        out.headers = raw.substr(0, split);
        out.body = raw.substr(split + 4);
        // Chunked responses are not expected from this server (Beast
        // sets Content-Length via prepare_payload for string bodies).
    }
    return out;
}

struct ShareFixture {
    static constexpr int64_t CHAT = -1001234567890LL;
    fs::path root;
    FakeTransport fake;
    std::unique_ptr<tv::TeleVault> vault;
    std::string content;

    ShareFixture() {
        root = fs::temp_directory_path() /
               ("tv_share_" + std::to_string(::getpid()) + "_" +
                std::to_string(reinterpret_cast<uintptr_t>(this)));
        fs::remove_all(root);
        fs::create_directories(root);
        ::setenv("XDG_CONFIG_HOME", root.c_str(), 1);
        ::setenv("XDG_DATA_HOME", root.c_str(), 1);
        auto cfg = tv::ConfigManager::instance().get();
        cfg.channel_id = CHAT;
        cfg.chunk_size = 64 * 1024;
        tv::ConfigManager::instance().set(cfg);
        fake.set_channel(CHAT);
        vault = std::make_unique<tv::TeleVault>(fake);
        EXPECT_TRUE(vault->initialize(CHAT));

        content = "hello share world — F-11 test payload";
        auto p = root / "hello.txt";
        std::ofstream(p, std::ios::binary) << content;
        tv::VaultOptions opts;
        opts.encrypted = false;
        opts.compressed = false;
        opts.fastcdc = false;
        EXPECT_TRUE(vault->push(p.string(), opts));
    }
    ~ShareFixture() { fs::remove_all(root); }

    tv::ShareOptions share_opts(uint16_t port) {
        tv::ShareOptions o;
        o.remote_path = "hello.txt";
        o.host = "127.0.0.1";
        o.port = port;
        o.pin = "246810";
        o.expires_in = std::chrono::seconds(0);
        return o;
    }
};

}  // namespace

TEST(ShareServerF11, DefaultsAndTokenRules) {
    tv::ShareOptions o;
    EXPECT_EQ(o.host, "127.0.0.1");

    auto t1 = tv::detail::generate_share_token(32, ::RAND_bytes);
    auto t2 = tv::detail::generate_share_token(32, ::RAND_bytes);
    ASSERT_EQ(t1.size(), 64u);
    EXPECT_TRUE(std::all_of(t1.begin(), t1.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    }));
    EXPECT_NE(t1, t2);

    // The old code returned the constant "tvshare12345678" here.
    auto failing = [](unsigned char*, int) { return 0; };
    EXPECT_TRUE(tv::detail::generate_share_token(32, failing).empty());
}

TEST(ShareServerF11, PinFlowCookieAndHeader) {
    ShareFixture fx;
    tv::ShareServer server(*fx.vault);
    ASSERT_TRUE(server.start(fx.share_opts(18099), false));
    const std::string base = "/s/" + server.token();

    // No PIN presented -> the form, and no ?pin= anywhere in it.
    auto form = http_request(18099, "GET", base + "/");
    ASSERT_EQ(form.status, 200);
    EXPECT_NE(form.body.find("Protected Share"), std::string::npos);
    EXPECT_EQ(form.body.find("?pin="), std::string::npos);

    // The query parameter is no longer an auth channel.
    auto via_query = http_request(18099, "GET", base + "/?pin=246810");
    ASSERT_EQ(via_query.status, 200);
    EXPECT_NE(via_query.body.find("Protected Share"), std::string::npos)
        << "?pin= must not authenticate";

    // Wrong PIN via POST -> form again (and a recorded failure).
    auto wrong = http_request(18099, "POST", base + "/", {}, "pin=000000");
    ASSERT_EQ(wrong.status, 200);
    EXPECT_NE(wrong.body.find("Protected Share"), std::string::npos);

    // Correct PIN via POST -> 302 + cookie, PIN not in the Location.
    auto post = http_request(18099, "POST", base + "/", {}, "pin=246810");
    ASSERT_EQ(post.status, 302);
    auto cookie = post.header("Set-Cookie");
    EXPECT_NE(cookie.find("tv_pin=246810"), std::string::npos);
    EXPECT_NE(cookie.find("HttpOnly"), std::string::npos);
    EXPECT_EQ(post.header("Location").find("pin"), std::string::npos);

    // Cookie auth reaches the share page; its links carry no PIN.
    auto page = http_request(18099, "GET", base + "/",
                             {{"Cookie", "tv_pin=246810"}});
    ASSERT_EQ(page.status, 200);
    EXPECT_NE(page.body.find("Download File"), std::string::npos);
    EXPECT_EQ(page.body.find("?pin="), std::string::npos);

    // Cookie auth reaches the file bytes.
    auto dl = http_request(18099, "GET", base + "/download",
                           {{"Cookie", "tv_pin=246810"}});
    ASSERT_EQ(dl.status, 200);
    EXPECT_EQ(dl.body, fx.content);

    // Header auth (API clients) also reaches the bytes.
    auto hdr = http_request(18099, "GET", base + "/download",
                            {{"X-Pin", "246810"}});
    ASSERT_EQ(hdr.status, 200);
    EXPECT_EQ(hdr.body, fx.content);

    server.stop();
}

TEST(ShareServerF11, RateLimitR5) {
    ShareFixture fx;
    tv::ShareServer server(*fx.vault);
    ASSERT_TRUE(server.start(fx.share_opts(18100), false));
    const std::string base = "/s/" + server.token();

    // Five failed attempts are tolerated (form, not 429)...
    for (int i = 0; i < 5; ++i) {
        auto r = http_request(18100, "GET", base + "/", {{"X-Pin", "000000"}});
        ASSERT_EQ(r.status, 200) << "attempt " << (i + 1);
    }
    // ...the next request from the same source is refused with 429,
    // even though it presents the CORRECT pin (lockout is per source).
    auto sixth = http_request(18100, "GET", base + "/", {{"X-Pin", "246810"}});
    EXPECT_EQ(sixth.status, 429);

    server.stop();
}

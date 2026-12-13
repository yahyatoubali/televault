#include "qr.hpp"
#include <qrcodegen.hpp>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
#ifndef _WIN32
#include <cerrno>
#include <sys/select.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

namespace tv {

namespace {

// F-9 (audit S10): the tg:// login link is a live credential while it
// is pending — it must not sit in scrollback or captured stdout. The
// link text is masked by default and revealed only on Enter.
//
// F-26 (Auditor's refinement, controlling): the reveal reader must NOT
// be a thread blocked in getline for the rest of the process — when
// the QR state expires and the flow falls back to the typed code
// prompt, such a thread swallows the code's first line (and would
// race any later prompt, 2FA included). Instead the reader polls
// stdin in ~200 ms slices gated on the QR-pending flag: it consumes a
// line only while the flag is set and exits within one poll interval
// of the flag clearing. A generation counter retires a stale reader
// when a new QR supersedes the old one.
std::atomic<bool> g_qr_pending{false};
std::atomic<uint64_t> g_qr_generation{0};

bool stdin_ready_within(std::chrono::milliseconds slice) {
#ifndef _WIN32
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(STDIN_FILENO, &rfds);
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(slice.count() / 1000);
    tv.tv_usec = static_cast<suseconds_t>((slice.count() % 1000) * 1000);
    int r = ::select(STDIN_FILENO + 1, &rfds, nullptr, nullptr, &tv);
    if (r < 0) return errno == EINTR; // interrupted: re-check the flag
    return r > 0 && FD_ISSET(STDIN_FILENO, &rfds);
#else
    HANDLE hin = ::GetStdHandle(STD_INPUT_HANDLE);
    if (hin == INVALID_HANDLE_VALUE) {
        std::this_thread::sleep_for(slice);
        return false;
    }
    return ::WaitForSingleObject(hin, static_cast<DWORD>(slice.count())) == WAIT_OBJECT_0;
#endif
}

void reveal_link_on_enter(const std::string& link) {
    const uint64_t gen = g_qr_generation.fetch_add(1) + 1;
    g_qr_pending.store(true);
    std::thread([link, gen] {
        while (g_qr_pending.load() && g_qr_generation.load() == gen) {
            if (!stdin_ready_within(std::chrono::milliseconds(200))) continue;
            // Re-check after the wait: the flag may have cleared while
            // input arrived — in that case the line belongs to
            // whatever prompt comes next, not to us.
            if (!g_qr_pending.load() || g_qr_generation.load() != gen) return;
            std::string line;
            if (std::getline(std::cin, line)) {
                std::cout << "\nLogin link: " << link << "\n" << std::flush;
            }
            return;
        }
    }).detach();
    std::cout << "Link (if the code won't scan): press Enter to reveal it here.\n";
}

} // namespace

void set_qr_link_pending(bool pending) noexcept {
    g_qr_pending.store(pending);
    if (!pending) {
        // Retire any live reveal reader even if it is mid-slice.
        g_qr_generation.fetch_add(1);
    }
}

using qrcodegen::QrCode;

std::string render_qr_ansi(const std::string& text) {
    if (text.empty()) {
        throw std::runtime_error("Cannot render QR code for empty text");
    }
    // Medium error correction survives terminal font quirks; best mask keeps
    // dense Telegram links scannable.
    QrCode qr = QrCode::encodeText(text.c_str(), QrCode::Ecc::MEDIUM);
    constexpr int kQuiet = 2; // quiet zone, modules
    const int size = qr.getSize();
    std::string out;
    out.reserve(static_cast<size_t>(size + 2 * kQuiet) *
                static_cast<size_t>(size + 2 * kQuiet + 1) * 2);
    for (int y = -kQuiet; y < size + kQuiet; ++y) {
        for (int x = -kQuiet; x < size + kQuiet; ++x) {
            out += qr.getModule(x, y) ? "██" : "  ";
        }
        out += '\n';
    }
    return out;
}

void print_login_qr(const std::string& link) noexcept {
    try {
        std::cout << "\n\x1b[1;36m┌─────────────────────────────────────────────────────────────┐\x1b[0m\n"
                     "\x1b[1;36m│\x1b[0m Scan this QR code with Telegram on your phone:              "
                     "\x1b[1;36m│\x1b[0m\n"
                     "\x1b[1;36m│\x1b[0m Settings → Devices → Link Desktop Device                   "
                     "\x1b[1;36m│\x1b[0m\n"
                     "\x1b[1;36m└─────────────────────────────────────────────────────────────┘\x1b[0m\n\n";
        std::cout << render_qr_ansi(link) << '\n';
        reveal_link_on_enter(link);
        std::cout << "\nWaiting for confirmation from your Telegram device...\n" << std::flush;
    } catch (const std::exception& e) {
        std::cout << "\nCould not render QR code (" << e.what() << ").\n"
                     "Open the login link on a device with Telegram instead:\n";
        reveal_link_on_enter(link);
        std::cout << "Waiting for confirmation...\n" << std::flush;
    }
}

} // namespace tv

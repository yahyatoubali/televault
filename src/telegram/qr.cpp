#include "qr.hpp"
#include <qrcodegen.hpp>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace tv {

namespace {

// F-9 (audit S10): the tg:// login link is a live credential while it
// is pending — it must not sit in scrollback or captured stdout. The
// link text is masked by default; a detached thread reveals it only
// when the user presses Enter. (Non-blocking by design: the auth loop
// that called print_login_qr must keep processing updates, so the
// reveal can never wait on this thread.)
void reveal_link_on_enter(const std::string& link) {
    std::thread([link] {
        std::string line;
        std::getline(std::cin, line);
        std::cout << "\nLogin link: " << link << "\n" << std::flush;
    }).detach();
    std::cout << "Link (if the code won't scan): press Enter to reveal it here.\n";
}

} // namespace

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

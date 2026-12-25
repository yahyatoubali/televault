#include "platform.hpp"
#include <unistd.h>
#include <cstdlib>
#include <iostream>
#include <string>
#ifndef _WIN32
#include <termios.h>
#else
#include <windows.h>
#include <io.h>
#endif

#if defined(__APPLE__) && defined(__MACH__)
#include <sys/types.h>
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sys/sysinfo.h>
#endif

namespace tv {

SystemInfo get_system_info() {
    SystemInfo info{};
    info.page_size = sysconf(_SC_PAGESIZE);

#if defined(__APPLE__) && defined(__MACH__)
    int64_t mem = 0;
    size_t len = sizeof(mem);
    if (sysctlbyname("hw.memsize", &mem, &len, nullptr, 0) == 0) {
        info.total_ram = mem;
    } else {
        info.total_ram = sysconf(_SC_PHYS_PAGES) * info.page_size;
    }
    info.cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
    info.os_name = "macOS";
#elif defined(__linux__)
    info.total_ram = sysconf(_SC_PHYS_PAGES) * info.page_size;
    info.cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
    info.os_name = "Linux";
#elif defined(_WIN32)
    info.total_ram = sysconf(_SC_PHYS_PAGES) * info.page_size;
    info.cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
    info.os_name = "Windows";
#else
    info.total_ram = sysconf(_SC_PHYS_PAGES) * info.page_size;
    info.cpu_count = sysconf(_SC_NPROCESSORS_ONLN);
    info.os_name = "Unknown";
#endif

    return info;
}

bool is_low_resource_system() {
    auto info = get_system_info();
    return info.total_ram < 2LL * 1024 * 1024 * 1024 || info.cpu_count <= 2;
}

std::optional<std::string> detect_terminal() {
    if (auto* term = std::getenv("TERM")) return std::string(term);
    if (auto* term_prog = std::getenv("TERM_PROGRAM")) return std::string(term_prog);
    return std::nullopt;
}

bool supports_kitty_protocol() {
    if (auto* term = std::getenv("TERM")) {
        return std::string_view(term).find("kitty") != std::string_view::npos;
    }
    return false;
}

std::string get_temp_dir() {
    if (auto* tmp = std::getenv("TMPDIR")) return tmp;
    if (auto* tmp = std::getenv("TMP")) return tmp;
    return "/tmp";
}

std::optional<std::string> read_secret_line(std::string_view prompt) {
#ifndef _WIN32
    const bool tty = ::isatty(STDIN_FILENO) != 0;
    termios saved {};
    bool echo_off = false;
    if (tty && ::tcgetattr(STDIN_FILENO, &saved) == 0) {
        termios noecho = saved;
        noecho.c_lflag &= ~static_cast<tcflag_t>(ECHO); // keep ICANON: line editing still works
        echo_off = ::tcsetattr(STDIN_FILENO, TCSADRAIN, &noecho) == 0;
    }
    // RAII: the saved termios is restored on every exit path, including
    // EOF and stream failure — a user's terminal must never be left
    // with echo off.
    struct EchoGuard {
        bool active;
        const termios* saved;
        ~EchoGuard() {
            if (active) ::tcsetattr(STDIN_FILENO, TCSADRAIN, saved);
        }
    } guard{echo_off, &saved};
#else
    const bool tty = ::_isatty(::_fileno(stdin)) != 0;
    HANDLE hin = ::GetStdHandle(STD_INPUT_HANDLE);
    DWORD saved_mode = 0;
    bool echo_off = false;
    if (tty && hin != INVALID_HANDLE_VALUE && ::GetConsoleMode(hin, &saved_mode)) {
        echo_off = ::SetConsoleMode(hin, saved_mode & ~static_cast<DWORD>(ENABLE_ECHO_INPUT)) != 0;
    }
    struct EchoGuard {
        bool active;
        HANDLE hin;
        DWORD saved;
        ~EchoGuard() {
            if (active) ::SetConsoleMode(hin, saved);
        }
    } guard{echo_off, hin, saved_mode};
#endif
    // Finding 3: the prompt is printed only after echo is off. Printing it
    // first opened a window in which input arriving before the tcsetattr
    // (fast typing, paste, a harness writing at the prompt) echoed in clear.
    std::cout << prompt << std::flush;
    std::string line;
    if (!std::getline(std::cin, line)) {
        return std::string{}; // EOF: empty (guard restores echo)
    }
    if (guard.active) {
        std::cout << "\n"; // the user's Enter no longer echoes one
    }
    return line;
}

} // namespace tv

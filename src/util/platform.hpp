#pragma once

#include <string>
#include <optional>

namespace tv {

struct SystemInfo {
    long page_size{};
    long total_ram{};
    int cpu_count{};
    std::string os_name;
};

[[nodiscard]] SystemInfo get_system_info();
[[nodiscard]] bool is_low_resource_system();
[[nodiscard]] std::optional<std::string> detect_terminal();
[[nodiscard]] bool supports_kitty_protocol();
[[nodiscard]] std::string get_temp_dir();

// F-9: read one line from stdin with terminal echo disabled when stdin
// is a TTY (POSIX termios / Windows console mode), restored on every
// exit path. On a non-TTY stdin (pipe, file, automation) the line is
// read plainly, so scripts and tests are unaffected. The prompt is
// printed first either way. Returns the line without its newline
// (empty string on EOF). The content is never logged.
[[nodiscard]] std::optional<std::string> read_secret_line(std::string_view prompt);

} // namespace tv

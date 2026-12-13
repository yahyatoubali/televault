#include "tui.hpp"
#include "../core/vault.hpp"
#include "../core/app_context.hpp"
#include "../util/format.hpp"
#include "../webdav/stream_server.hpp"
#include "../webdav/share_server.hpp"
#include "../preview/preview.hpp"

#include <ftxui/component/component.hpp>
#include <ftxui/component/component_base.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/mouse.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>
#include <ftxui/screen/color.hpp>
#include <ftxui/screen/terminal.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <csignal>

#if !defined(_WIN32)
#include <termios.h>
#include <unistd.h>
#endif

namespace tv {

namespace tui {

std::string get_file_icon(const std::string& filename) {
    auto dot_pos = filename.find_last_of('.');
    std::string ext = (dot_pos != std::string::npos) ? filename.substr(dot_pos + 1) : "";
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "gif" || ext == "webp" ||
        ext == "svg" || ext == "bmp" || ext == "ico" || ext == "tiff") {
        return "🖼️ ";
    }
    if (ext == "mp4" || ext == "mkv" || ext == "avi" || ext == "mov" || ext == "webm" ||
        ext == "m4v" || ext == "wmv" || ext == "flv") {
        return "🎬 ";
    }
    if (ext == "mp3" || ext == "wav" || ext == "ogg" || ext == "flac" || ext == "aac" ||
        ext == "m4a" || ext == "opus") {
        return "🎵 ";
    }
    if (ext == "zip" || ext == "tar" || ext == "gz" || ext == "bz2" || ext == "xz" ||
        ext == "7z" || ext == "rar" || ext == "zst") {
        return "📦 ";
    }
    if (ext == "cpp" || ext == "hpp" || ext == "c" || ext == "h" || ext == "py" ||
        ext == "js" || ext == "ts" || ext == "rs" || ext == "go" || ext == "sh" ||
        ext == "json" || ext == "yaml" || ext == "toml" || ext == "html" || ext == "css") {
        return "💻 ";
    }
    if (ext == "pdf" || ext == "doc" || ext == "docx" || ext == "txt" || ext == "md" ||
        ext == "csv" || ext == "xlsx" || ext == "pptx") {
        return "📄 ";
    }
    return "📁 ";
}

std::string format_file_size(uint64_t bytes) {
    constexpr uint64_t KB = 1024;
    constexpr uint64_t MB = KB * 1024;
    constexpr uint64_t GB = MB * 1024;
    constexpr uint64_t TB = GB * 1024;

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1);

    if (bytes >= TB) {
        ss << (static_cast<double>(bytes) / static_cast<double>(TB)) << " TB";
    } else if (bytes >= GB) {
        ss << (static_cast<double>(bytes) / static_cast<double>(GB)) << " GB";
    } else if (bytes >= MB) {
        ss << (static_cast<double>(bytes) / static_cast<double>(MB)) << " MB";
    } else if (bytes >= KB) {
        ss << (static_cast<double>(bytes) / static_cast<double>(KB)) << " KB";
    } else {
        ss << bytes << " B";
    }
    return ss.str();
}

std::string format_time_point(std::chrono::system_clock::time_point tp) {
    auto time_t_val = std::chrono::system_clock::to_time_t(tp);
    std::tm tm_buf{};
#if defined(_WIN32)
    localtime_s(&tm_buf, &time_t_val);
#else
    localtime_r(&time_t_val, &tm_buf);
#endif
    std::ostringstream ss;
    ss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M");
    return ss.str();
}

FileFilterCategory classify_category(const std::string& filename) {
    auto dot_pos = filename.find_last_of('.');
    if (dot_pos == std::string::npos) return FileFilterCategory::Other;
    std::string ext = filename.substr(dot_pos + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    if (ext == "mp4" || ext == "mkv" || ext == "avi" || ext == "mov" || ext == "webm" ||
        ext == "m4v" || ext == "wmv" || ext == "flv" || ext == "mp3" || ext == "wav" ||
        ext == "ogg" || ext == "flac" || ext == "aac" || ext == "m4a" || ext == "opus" ||
        ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "gif" || ext == "webp" ||
        ext == "svg" || ext == "bmp") {
        return FileFilterCategory::Media;
    }
    if (ext == "pdf" || ext == "doc" || ext == "docx" || ext == "txt" || ext == "md" ||
        ext == "csv" || ext == "xlsx" || ext == "pptx" || ext == "epub") {
        return FileFilterCategory::Documents;
    }
    if (ext == "cpp" || ext == "hpp" || ext == "c" || ext == "h" || ext == "py" ||
        ext == "js" || ext == "ts" || ext == "rs" || ext == "go" || ext == "sh" ||
        ext == "json" || ext == "yaml" || ext == "toml" || ext == "html" || ext == "css" ||
        ext == "sql" || ext == "cmake") {
        return FileFilterCategory::Code;
    }
    if (ext == "zip" || ext == "tar" || ext == "gz" || ext == "bz2" || ext == "xz" ||
        ext == "7z" || ext == "rar" || ext == "zst" || ext == "iso") {
        return FileFilterCategory::Archives;
    }
    return FileFilterCategory::Other;
}

bool is_media_file(const std::string& filename) {
    return classify_category(filename) == FileFilterCategory::Media;
}

static std::string escape_shell_arg(const std::string& arg) {
    std::string res = "'";
    for (char c : arg) {
        if (c == '\'') {
            res += "'\\''";
        } else {
            res += c;
        }
    }
    res += "'";
    return res;
}

std::string get_default_opener_command(const std::string& path_or_url) {
    std::string safe_target = escape_shell_arg(path_or_url);
#if defined(_WIN32)
    return "cmd.exe /c start \"\" " + safe_target;
#elif defined(__APPLE__)
    return "open " + safe_target;
#else
    return "xdg-open " + safe_target;
#endif
}

std::vector<int> filter_file_indices(const std::vector<FileEntry>& files, const std::string& query) {
    return filter_file_indices_categorized(files, query, FileFilterCategory::All);
}

std::vector<int> filter_file_indices_categorized(
    const std::vector<FileEntry>& files,
    const std::string& query,
    FileFilterCategory category)
{
    std::vector<int> result;
    std::string query_lower = query;
    std::transform(query_lower.begin(), query_lower.end(), query_lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    for (size_t i = 0; i < files.size(); ++i) {
        const auto& file = files[i];

        if (category != FileFilterCategory::All) {
            if (classify_category(file.name) != category) {
                continue;
            }
        }

        if (query_lower.empty()) {
            result.push_back(static_cast<int>(i));
            continue;
        }

        std::string name_lower = file.name;
        std::transform(name_lower.begin(), name_lower.end(), name_lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });

        if (name_lower.find(query_lower) != std::string::npos ||
            file.id.find(query_lower) != std::string::npos) {
            result.push_back(static_cast<int>(i));
        }
    }
    return result;
}

void launch_external_async(const std::string& command) {
    std::thread([command]() {
#if defined(_WIN32)
        int res = ::system(command.c_str());
        (void)res;
#else
        std::string bg_cmd = "(" + command + ") >/dev/null 2>&1 &";
        int res = ::system(bg_cmd.c_str());
        (void)res;
#endif
    }).detach();
}

} // namespace tui

using namespace tui;

namespace {

// ── RAII Terminal Restoration Guard ──────────────────────────────────────────
struct TerminalGuard {
    TerminalGuard() {
#if !defined(_WIN32)
        if (::isatty(STDIN_FILENO)) {
            if (::tcgetattr(STDIN_FILENO, &orig_termios_) == 0) {
                has_termios_ = true;
            }
        }
#endif
    }

    ~TerminalGuard() {
        restore();
    }

    void restore() {
        if (restored_) return;
        restored_ = true;
        // Escape sequence to reset mouse tracking, cursor, and alternate screen buffer
        const char reset_seq[] = "\033[?1000l\033[?1002l\033[?1003l\033[?1006l\033[?1049l\033[?25h\033[0m\n";
#if !defined(_WIN32)
        ssize_t w = ::write(STDOUT_FILENO, reset_seq, sizeof(reset_seq) - 1);
        (void)w;
        if (has_termios_) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios_);
        }
#else
        (void)reset_seq;
#endif
    }

private:
    bool restored_{false};
#if !defined(_WIN32)
    bool has_termios_{false};
    struct termios orig_termios_{};
#endif
};

static std::atomic<ftxui::ScreenInteractive*> g_active_tui_screen{nullptr};

static void tui_signal_handler(int sig) {
    if (sig == SIGINT || sig == SIGTERM) {
        auto* s = g_active_tui_screen.load();
        if (s) {
            s->Exit();
        }
    }
}

enum ModalMode : int {
    ModalNone = 0,
    ModalUpload = 1,
    ModalDownload = 2,
    ModalPreview = 3,
    ModalDeleteConfirm = 4,
    ModalShare = 5,
    ModalHelp = 6,
    ModalAuth = 7
};

enum ViewTab : int {
    ViewTabFiles = 0,
    ViewTabTrash = 1,
    ViewTabStats = 2
};

enum class ActiveFocusArea {
    Sidebar,
    Search,
    FileTable,
    Inspector
};

// ── Interactive File Table Component ─────────────────────────────────────────
class FileTableComponent : public ftxui::ComponentBase {
public:
    using SelectCallback = std::function<void(int)>;
    using ActionCallback = std::function<void()>;
    using FocusChangeCallback = std::function<void(ActiveFocusArea)>;

    FileTableComponent(
        const std::vector<FileEntry>& files,
        const std::vector<int>& filtered_indices,
        int& selected_index,
        SelectCallback on_select,
        ActionCallback on_open,
        FocusChangeCallback on_focus_change)
        : files_(files),
          filtered_indices_(filtered_indices),
          selected_index_(selected_index),
          on_select_(std::move(on_select)),
          on_open_(std::move(on_open)),
          on_focus_change_(std::move(on_focus_change)) {}

    bool Focusable() const override { return true; }

    bool OnEvent(ftxui::Event event) override {
        if (filtered_indices_.empty()) return false;

        // Mouse interaction
        if (event.is_mouse()) {
            const auto& mouse = event.mouse();
            if (box_.Contain(mouse.x, mouse.y)) {
                TakeFocus();
                if (on_focus_change_) on_focus_change_(ActiveFocusArea::FileTable);

                if (mouse.button == ftxui::Mouse::WheelUp) {
                    move_selection(-1);
                    return true;
                }
                if (mouse.button == ftxui::Mouse::WheelDown) {
                    move_selection(1);
                    return true;
                }

                if (mouse.button == ftxui::Mouse::Left && mouse.motion == ftxui::Mouse::Pressed) {
                    // Header row = y_min + 1, separator = y_min + 2, rows start at y_min + 3
                    int clicked_visual_row = mouse.y - (box_.y_min + 3);
                    if (clicked_visual_row >= 0 && clicked_visual_row < visible_count_) {
                        int target_index = scroll_offset_ + clicked_visual_row;
                        if (target_index >= 0 && target_index < static_cast<int>(filtered_indices_.size())) {
                            if (target_index == selected_index_) {
                                if (on_open_) on_open_();
                            } else {
                                selected_index_ = target_index;
                                if (on_select_) on_select_(selected_index_);
                            }
                            return true;
                        }
                    }
                }
            }
        }

        // Keyboard Navigation
        if (event == ftxui::Event::ArrowUp || event == ftxui::Event::Character('k')) {
            move_selection(-1);
            return true;
        }
        if (event == ftxui::Event::ArrowDown || event == ftxui::Event::Character('j')) {
            move_selection(1);
            return true;
        }
        if (event == ftxui::Event::PageUp) {
            move_selection(-10);
            return true;
        }
        if (event == ftxui::Event::PageDown) {
            move_selection(10);
            return true;
        }
        if (event == ftxui::Event::Home || event == ftxui::Event::Character('g')) {
            selected_index_ = 0;
            clamp_and_notify();
            return true;
        }
        if (event == ftxui::Event::End || event == ftxui::Event::Character('G')) {
            selected_index_ = std::max(0, static_cast<int>(filtered_indices_.size()) - 1);
            clamp_and_notify();
            return true;
        }
        if (event == ftxui::Event::Return || event == ftxui::Event::Character('o') || event == ftxui::Event::Character('O')) {
            if (on_open_) on_open_();
            return true;
        }
        if (event == ftxui::Event::ArrowLeft || event == ftxui::Event::Character('h')) {
            if (on_focus_change_) on_focus_change_(ActiveFocusArea::Sidebar);
            return true;
        }
        if (event == ftxui::Event::ArrowRight || event == ftxui::Event::Character('l')) {
            if (on_focus_change_) on_focus_change_(ActiveFocusArea::Inspector);
            return true;
        }

        return false;
    }

    void reset_scroll() {
        scroll_offset_ = 0;
    }

    ftxui::Element Render() override {
        using namespace ftxui;

        Elements rows;

        // F-22a: at narrow widths the fixed columns (~59 chars) used to
        // crush the flex Name column to zero. Name now has a floor, and
        // below width 70 the Modified column yields and the security tag
        // shortens. box_ holds the previous frame's width; 0 (first
        // frame) renders the full set.
        int table_width = box_.x_max - box_.x_min;
        bool compact_cols = (table_width > 0 && table_width < 70);

        // Table Header
        Elements header = {
            text("   ") | bold,
            text("Name") | bold | color(Color::Cyan) | flex | size(WIDTH, GREATER_THAN, 16),
            text("Size      ") | bold | color(Color::Cyan),
            text("Chunks  ") | bold | color(Color::Cyan),
            text("Security      ") | bold | color(Color::Cyan),
            text("Version ") | bold | color(Color::Cyan),
        };
        if (!compact_cols) {
            header.push_back(text("Modified           ") | bold | color(Color::Cyan));
        }
        rows.push_back(hbox(std::move(header)) | bgcolor(Color::RGB(24, 30, 42)));
        rows.push_back(separator());

        if (filtered_indices_.empty()) {
            rows.push_back(
                hbox({
                    filler(),
                    text("  (No files match current filter or channel is empty)  ") | color(Color::GrayLight) | dim,
                    filler()
                }) | size(HEIGHT, EQUAL, 4)
            );
            visible_count_ = 0;
        } else {
            int available_height = std::max(2, (box_.y_max > box_.y_min) ? (box_.y_max - box_.y_min - 3) : 15);
            clamp_scroll(available_height);
            int max_display = std::min<int>(filtered_indices_.size(), scroll_offset_ + available_height);
            visible_count_ = std::max(0, max_display - scroll_offset_);

            for (int i = scroll_offset_; i < max_display; ++i) {
                if (i < 0 || i >= static_cast<int>(filtered_indices_.size())) break;
                int file_idx = filtered_indices_[i];
                if (file_idx < 0 || file_idx >= static_cast<int>(files_.size())) continue;

                const auto& file = files_[file_idx];
                bool is_selected = (i == selected_index_);

                std::string icon = get_file_icon(file.name);
                std::string enc_tag = file.encrypted
                    ? (compact_cols ? "✓ AES" : "✓ AES-256")
                    : (compact_cols ? "○" : "○ Plain  ");
                auto enc_color = file.encrypted ? Color::Green : Color::GrayLight;

                std::string ver_str = std::format("v{}", file.version > 0 ? file.version : 1);

                Elements row_elems = {
                    text(is_selected ? " ▶ " : "   ") | color(Color::Cyan) | bold,
                    text(icon + file.name) | flex | size(WIDTH, GREATER_THAN, 16),
                    text(std::format("{:>9}", format_file_size(file.size))),
                    text("  "),
                    text(std::format("{:>6}", file.chunk_count)),
                    text("  "),
                    text(enc_tag) | color(enc_color),
                    text("  "),
                    text(std::format("{:<7}", ver_str)) | color(Color::Yellow),
                    text(" "),
                };
                if (!compact_cols) {
                    row_elems.push_back(text(format_time_point(file.created_at)));
                    row_elems.push_back(text(" "));
                }
                auto row_content = hbox(std::move(row_elems));

                if (is_selected) {
                    if (Focused()) {
                        row_content = row_content | inverted | bold;
                    } else {
                        row_content = row_content | bgcolor(Color::RGB(35, 45, 65)) | bold;
                    }
                } else if (i % 2 == 1) {
                    row_content = row_content | bgcolor(Color::RGB(18, 22, 30));
                }

                rows.push_back(row_content);
            }
        }

        auto border_style = Focused() ? (borderRounded | color(Color::Cyan)) : borderRounded;
        return vbox(std::move(rows)) | flex | border_style | reflect(box_);
    }

private:
    void move_selection(int delta) {
        if (filtered_indices_.empty()) {
            selected_index_ = 0;
            return;
        }
        selected_index_ = std::clamp<int>(
            selected_index_ + delta, 0, static_cast<int>(filtered_indices_.size()) - 1);
        clamp_and_notify();
    }

    void clamp_and_notify() {
        if (filtered_indices_.empty()) {
            selected_index_ = 0;
        } else {
            selected_index_ = std::clamp<int>(
                selected_index_, 0, static_cast<int>(filtered_indices_.size()) - 1);
        }
        clamp_scroll(15);
        if (on_select_) on_select_(selected_index_);
    }

    void clamp_scroll(int max_visible) {
        int total = static_cast<int>(filtered_indices_.size());
        if (total <= 0) {
            scroll_offset_ = 0;
            return;
        }
        if (selected_index_ < 0) selected_index_ = 0;
        if (selected_index_ >= total) selected_index_ = total - 1;

        if (selected_index_ < scroll_offset_) {
            scroll_offset_ = selected_index_;
        }
        if (selected_index_ >= scroll_offset_ + max_visible) {
            scroll_offset_ = selected_index_ - max_visible + 1;
        }
        scroll_offset_ = std::clamp(scroll_offset_, 0, std::max(0, total - 1));
    }

    const std::vector<FileEntry>& files_;
    const std::vector<int>& filtered_indices_;
    int& selected_index_;
    int scroll_offset_{0};
    int visible_count_{0};
    ftxui::Box box_;
    SelectCallback on_select_;
    ActionCallback on_open_;
    FocusChangeCallback on_focus_change_;
};

} // namespace

class TUI::Impl {
public:
    struct AsyncState {
        std::atomic<bool> running{false};
        std::atomic<float> progress{0.0f};
        mutable std::mutex mutex;
        std::string status_text;
        std::string preview_content;
        std::string preview_title;
        std::atomic<bool> preview_loading{false};

        void set_status(std::string text) {
            std::lock_guard lock(mutex);
            status_text = std::move(text);
        }

        std::string get_status() const {
            std::lock_guard lock(mutex);
            return status_text;
        }

        void set_preview(std::string title, std::string content) {
            std::lock_guard lock(mutex);
            preview_title = std::move(title);
            preview_content = std::move(content);
        }

        std::pair<std::string, std::string> get_preview() const {
            std::lock_guard lock(mutex);
            return {preview_title, preview_content};
        }
    };

    explicit Impl(TeleVault& vault) : vault_(&vault) {
        refresh_files();
    }

    explicit Impl(AppContext& ctx, bool demo_mode = false)
        : ctx_(&ctx), vault_(ctx.vault.get()), demo_mode_(demo_mode) {
        if (demo_mode || std::getenv("TELEVAULT_DEMO") != nullptr) {
            demo_mode_ = true;
            setup_demo_files();
        } else if (vault_) {
            refresh_files();
        } else {
            // Not connected yet - start directly in Auth view
            modal_mode_ = ModalAuth;
            status_message_ = "Authentication required. Connect to Telegram or use Demo mode.";
        }
    }

    ~Impl() {
        {
            std::lock_guard lock(workers_mutex_);
            for (auto& t : workers_) {
                if (t.joinable()) {
                    t.join();
                }
            }
        }
        if (stream_server_) {
            try { stream_server_->stop(); } catch (...) {}
        }
        if (share_server_) {
            try { share_server_->stop(); } catch (...) {}
        }
    }

    template <typename F>
    void add_worker(F&& fn) {
        std::lock_guard lock(workers_mutex_);
        workers_.emplace_back(std::forward<F>(fn));
    }

    // F-32: post a worker completion so it PAINTS. A completion posted
    // as a bare Closure never reaches the screen on its own: FTXUI
    // v5.0.0's HandleTask runs a Closure without invalidating the
    // frame (F-31), RunOnce draws only when invalidated, and this app
    // requests no animation frames — the completion lands in state
    // and waits for an unrelated event. Post the Closure AND the
    // Event::Custom that invalidates: queue order is FIFO, so the
    // closure's state is in place before the Draw the event triggers,
    // in one drain cycle or two. Every worker completion in this file
    // goes through here; a bare screen.Post(closure) reintroduces
    // F-32. (Progress posts are not completions and stay as they are:
    // they already post Event::Custom, which is why progress always
    // painted and only the tail stranded.)
    static void post_completion(ftxui::ScreenInteractive& screen, ftxui::Closure closure) {
        screen.Post(std::move(closure));
        screen.Post(ftxui::Event::Custom);
    }

    void setup_demo_files() {
        files_ = {
            FileEntry{
                .id = "demo_f1",
                .name = "quarterly_financial_report.pdf",
                .size = 2457600,
                .hash = "b3a1d94f280e4b85c8f1",
                .encrypted = true,
                .compressed = true,
                .chunk_count = 3,
                .is_trashed = false,
                .version = 2,
                .created_at = std::chrono::system_clock::now() - std::chrono::hours(48)
            },
            FileEntry{
                .id = "demo_f2",
                .name = "product_presentation_2026.mp4",
                .size = 52428800,
                .hash = "9f2bc88019ac4de67b20",
                .encrypted = true,
                .compressed = false,
                .chunk_count = 12,
                .is_trashed = false,
                .version = 1,
                .created_at = std::chrono::system_clock::now() - std::chrono::hours(24)
            },
            FileEntry{
                .id = "demo_f3",
                .name = "database_vault_backup.tar.gz",
                .size = 134217728,
                .hash = "5c711289de4a90b14c33",
                .encrypted = true,
                .compressed = true,
                .chunk_count = 28,
                .is_trashed = false,
                .version = 4,
                .created_at = std::chrono::system_clock::now() - std::chrono::hours(12)
            },
            FileEntry{
                .id = "demo_f4",
                .name = "televault_core.cpp",
                .size = 45120,
                .hash = "e12f6719ab238c903d41",
                .encrypted = false,
                .compressed = true,
                .chunk_count = 1,
                .is_trashed = false,
                .version = 1,
                .created_at = std::chrono::system_clock::now() - std::chrono::hours(2)
            },
            FileEntry{
                .id = "demo_f5",
                .name = "deployment_config.yaml",
                .size = 3840,
                .hash = "7820cd3914a80bcde219",
                .encrypted = true,
                .compressed = true,
                .chunk_count = 1,
                .is_trashed = false,
                .version = 1,
                .created_at = std::chrono::system_clock::now() - std::chrono::minutes(30)
            }
        };

        total_bytes_ = 0;
        for (const auto& f : files_) {
            total_bytes_ += f.size;
        }
        apply_filter();
    }

    void run() {
        using namespace ftxui;

        TerminalGuard term_guard;
        auto screen = ScreenInteractive::Fullscreen();
        screen_ptr_ = &screen;
        g_active_tui_screen.store(&screen);

#if !defined(_WIN32)
        struct sigaction sa{}, old_int{}, old_term{};
        sa.sa_handler = tui_signal_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;
        sigaction(SIGINT, &sa, &old_int);
        sigaction(SIGTERM, &sa, &old_term);
#endif

        // ── Navigation Tabs ──────────────────────────────────────────────────
        const std::vector<std::string> tab_names = {
            "📁 All Files",
            "🗑️  Trash Bin",
            "📊 Storage Overview"
        };
        int active_tab_index = 0;
        auto tab_selector = Toggle(&tab_names, &active_tab_index);

        // ── Category Filters ─────────────────────────────────────────────────
        const std::vector<std::string> category_names = {
            "All", "Media", "Docs", "Code", "Archives"
        };
        int active_category_index = 0;
        auto category_selector = Radiobox(&category_names, &active_category_index);

        // ── Search Input Component ───────────────────────────────────────────
        auto input_search_opt = InputOption();
        input_search_opt.on_change = [&] {
            apply_filter();
        };
        input_search_opt.on_enter = [&] {
            focus_area_ = ActiveFocusArea::FileTable;
            if (file_table_component_) {
                file_table_component_->TakeFocus();
            }
        };
        auto search_component = Input(&search_query_, "Search files... (Press / to search, Enter to jump to files)", input_search_opt);

        // ── Modal State Variables ────────────────────────────────────────────
        std::string upload_path;
        std::string upload_password;
        bool upload_encrypt = true;
        bool upload_compress = true;

        std::string download_dest;
        std::string download_password;

        std::string delete_target_name;
        bool delete_permanent = false;

        std::string share_link_url;
        std::string share_target_name;

        // ── Dialog Inputs ────────────────────────────────────────────────────
        auto upload_input_path = Input(&upload_path, "/path/to/local/file");
        auto upload_input_pwd = Input(&upload_password, "Optional password");
        auto upload_cb_encrypt = Checkbox("Enable AES-256-GCM Encryption", &upload_encrypt);
        auto upload_cb_compress = Checkbox("Enable Zstandard Compression", &upload_compress);

        auto btn_upload_exec = Button("Start Upload", [&] {
            if (upload_state_.running || upload_path.empty()) return;
            std::error_code ec;
            if (!std::filesystem::exists(upload_path, ec) || ec) {
                upload_state_.set_status("Error: Local file does not exist or is unreadable!");
                return;
            }
            // F-25: a directory passes exists() and used to reach the
            // worker, which reported a bogus success. Only a regular
            // file may start an upload.
            if (!std::filesystem::is_regular_file(upload_path, ec) || ec) {
                upload_state_.set_status("Error: Path is not a regular file!");
                return;
            }
            upload_state_.running = true;
            upload_state_.progress = 0.0f;
            upload_state_.set_status("Uploading...");

            VaultOptions opts;
            opts.encrypted = upload_encrypt;
            opts.compressed = upload_compress;
            opts.password = upload_password;

            std::string path_to_push = upload_path;
            add_worker([this, path_to_push, opts, &screen] {
                bool success = false;
                if (demo_mode_ || !vault_) {
                    for (int step = 1; step <= 5; ++step) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(30));
                        upload_state_.progress = step / 5.0f;
                        upload_state_.set_status(std::format("Uploading chunks... ({}/5)", step));
                        screen.Post(Event::Custom);
                    }
                    success = true;
                } else {
                    try {
                        success = vault_->push(path_to_push, opts, [&](const ProgressInfo& info) {
                            if (info.total > 0) {
                                upload_state_.progress = static_cast<float>(info.current) / static_cast<float>(info.total);
                            }
                            upload_state_.set_status(std::format("{} ({}/{} - {:.1f} MB/s)",
                                info.stage, format_file_size(info.current), format_file_size(info.total),
                                info.speed / (1024.0 * 1024.0)));
                            screen.Post(Event::Custom);
                        });
                    } catch (const std::exception& e) {
                        upload_state_.set_status(std::format("Upload error: {}", e.what()));
                        success = false;
                    }
                }

                post_completion(screen, [this, success, path_to_push] {
                    upload_state_.running = false;
                    if (success) {
                        std::error_code ec;
                        std::string fn = std::filesystem::path(path_to_push).filename().string();
                        if (demo_mode_) {
                            files_.push_back(FileEntry{
                                .id = std::format("up_{}", files_.size() + 1),
                                .name = fn,
                                .size = std::filesystem::file_size(path_to_push, ec),
                                .hash = "b3mockhash",
                                .encrypted = true,
                                .compressed = true,
                                .chunk_count = 1,
                                .is_trashed = false,
                                .version = 1,
                                .created_at = std::chrono::system_clock::now()
                            });
                        }
                        status_message_ = std::format("✓ Upload complete: {}", fn);
                        refresh_files();
                        modal_mode_ = ModalNone;
                    } else {
                        upload_state_.set_status("Upload failed. Check connection or credentials.");
                    }
                });
            });
        });

        auto btn_upload_cancel = Button("Cancel", [&] {
            if (!upload_state_.running) modal_mode_ = ModalNone;
        });

        // F-22: the button row is a named component built ONCE. The modal
        // Renderer renders THIS row; building a fresh Container::Horizontal
        // in the Render lambda would re-parent the buttons out of the
        // event tree (D-PTY-1 — dead buttons).
        auto upload_btn_row = Container::Horizontal({btn_upload_exec, btn_upload_cancel});
        auto upload_container = Container::Vertical({
            upload_input_path,
            upload_input_pwd,
            upload_cb_encrypt,
            upload_cb_compress,
            upload_btn_row
        });

        auto download_input_dest = Input(&download_dest, "/path/to/downloaded/file");
        auto download_input_pwd = Input(&download_password, "Optional password");

        auto btn_download_exec = Button("Start Download", [&] {
            if (download_state_.running) return;
            auto* selected = get_selected_file();
            if (!selected) return;

            download_state_.running = true;
            download_state_.progress = 0.0f;
            download_state_.set_status("Starting download...");

            VaultOptions opts;
            opts.password = download_password;

            std::string vault_name = selected->name;
            std::string out_dest = download_dest.empty() ? vault_name : download_dest;

            add_worker([this, vault_name, out_dest, opts, &screen] {
                bool success = false;
                if (demo_mode_ || !vault_) {
                    for (int step = 1; step <= 5; ++step) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(30));
                        download_state_.progress = step / 5.0f;
                        download_state_.set_status(std::format("Downloading chunks... ({}/5)", step));
                        screen.Post(Event::Custom);
                    }
                    std::error_code ec;
                    std::ofstream out(out_dest);
                    out << "TeleVault Demo payload for " << vault_name << "\n";
                    success = true;
                } else {
                    try {
                        success = vault_->pull(vault_name, out_dest, opts, [&](const ProgressInfo& info) {
                            if (info.total > 0) {
                                download_state_.progress = static_cast<float>(info.current) / static_cast<float>(info.total);
                            }
                            download_state_.set_status(std::format("{} ({}/{} - {:.1f} MB/s)",
                                info.stage, format_file_size(info.current), format_file_size(info.total),
                                info.speed / (1024.0 * 1024.0)));
                            screen.Post(Event::Custom);
                        });
                    } catch (const std::exception& e) {
                        download_state_.set_status(std::format("Download error: {}", e.what()));
                        success = false;
                    }
                }

                post_completion(screen, [this, success, vault_name, out_dest] {
                    download_state_.running = false;
                    if (success) {
                        status_message_ = std::format("✓ Downloaded '{}' to '{}'", vault_name, out_dest);
                        modal_mode_ = ModalNone;
                    } else {
                        download_state_.set_status("Download failed. Check password or connection.");
                    }
                });
            });
        });

        auto btn_download_cancel = Button("Cancel", [&] {
            if (!download_state_.running) modal_mode_ = ModalNone;
        });

        auto download_btn_row = Container::Horizontal({btn_download_exec, btn_download_cancel});
        auto download_container = Container::Vertical({
            download_input_dest,
            download_input_pwd,
            download_btn_row
        });

        auto btn_delete_confirm = Button("Confirm", [&] {
            auto* selected = get_selected_file();
            if (selected) {
                std::string target = selected->name;
                bool ok = false;
                if (demo_mode_ || !vault_) {
                    // Update in-memory files list
                    auto it = std::find_if(files_.begin(), files_.end(), [&](const FileEntry& f) {
                        return f.name == target;
                    });
                    if (it != files_.end()) {
                        if (delete_permanent) {
                            files_.erase(it);
                        } else {
                            it->is_trashed = true;
                        }
                    }
                    ok = true;
                } else {
                    ok = vault_->delete_file(target, delete_permanent);
                }

                if (ok) {
                    status_message_ = delete_permanent
                        ? std::format("✓ Purged '{}' permanently", target)
                        : std::format("✓ Moved '{}' to trash", target);
                    refresh_files();
                } else {
                    status_message_ = std::format("✗ Failed to delete '{}'", target);
                }
            }
            modal_mode_ = ModalNone;
        });

        auto btn_delete_cancel = Button("Cancel", [&] {
            modal_mode_ = ModalNone;
        });

        auto delete_container = Container::Horizontal({
            btn_delete_confirm,
            btn_delete_cancel
        });

        auto btn_preview_close = Button("Close Preview (Esc)", [&] {
            modal_mode_ = ModalNone;
        });

        auto btn_share_close = Button("Close (Esc)", [&] {
            modal_mode_ = ModalNone;
        });

        auto btn_help_close = Button("Close (Esc)", [&] {
            modal_mode_ = ModalNone;
        });

        // ── Auth Modal Inputs & Buttons ──────────────────────────────────────
        std::string auth_phone;
        std::string auth_code;
        std::string auth_password;
        std::string auth_status = "Ready to authenticate with Telegram";
        bool auth_in_progress = false;

        auto auth_input_phone = Input(&auth_phone, "+1234567890 (international format)");
        auto auth_input_code = Input(&auth_code, "Telegram confirmation code");
        auto auth_input_pwd = Input(&auth_password, "2FA Password (if enabled)");

        auto btn_auth_qr = Button("Scan QR Code (Recommended)", [&] {
            if (auth_in_progress) return;
            auth_status = "QR login initiated. Scan with Telegram (Settings -> Devices).";
            if (ctx_ && !demo_mode_) {
                auth_in_progress = true;
                add_worker([this, &auth_status, &auth_in_progress, &screen] {
                    bool ok = ctx_->tg_client.login_qr([]() { return ""; });
                    post_completion(screen, [this, ok, &auth_status, &auth_in_progress] {
                        auth_in_progress = false;
                        if (ok) {
                            (void)ctx_->ensure_vault();
                            vault_ = ctx_->vault.get();
                            status_message_ = "✓ Successfully authenticated with Telegram!";
                            modal_mode_ = ModalNone;
                            refresh_files();
                        } else {
                            auth_status = "QR login failed or timed out. Try again or switch to Demo mode.";
                        }
                    });
                });
            } else {
                auth_status = "QR login ready in live MTProto mode. Use Demo mode for offline use.";
            }
        });

        auto btn_auth_submit = Button("Submit Phone/Code", [&] {
            if (auth_in_progress) return;
            if (auth_phone.empty()) {
                auth_status = "Please enter your phone number";
                return;
            }
            auth_status = "Authenticating with Telegram...";
            if (ctx_ && !demo_mode_) {
                auth_in_progress = true;
                std::string ph = auth_phone;
                std::string cd = auth_code;
                std::string pw = auth_password;
                add_worker([this, ph, cd, pw, &auth_status, &auth_in_progress, &screen] {
                    bool ok = ctx_->tg_client.login([cd]() { return cd; }, [pw]() { return pw; });
                    post_completion(screen, [this, ok, &auth_status, &auth_in_progress] {
                        auth_in_progress = false;
                        if (ok) {
                            (void)ctx_->ensure_vault();
                            vault_ = ctx_->vault.get();
                            status_message_ = "✓ Successfully authenticated with Telegram!";
                            modal_mode_ = ModalNone;
                            refresh_files();
                        } else {
                            auth_status = "Login failed. Check phone, code, or password.";
                        }
                    });
                });
            } else {
                auth_status = "Authentication requested. Use Demo mode for offline testing.";
            }
        });

        auto btn_auth_demo = Button("Explore in Demo / Offline Mode", [&] {
            demo_mode_ = true;
            setup_demo_files();
            modal_mode_ = ModalNone;
            status_message_ = "✓ Active in Demo / Offline Mode";
        });

        auto btn_auth_exit = Button("Quit (q)", [&] {
            screen.Exit();
        });

        auto auth_btn_row_main = Container::Horizontal({btn_auth_qr, btn_auth_submit});
        auto auth_btn_row_alt = Container::Horizontal({btn_auth_demo, btn_auth_exit});
        auto auth_container = Container::Vertical({
            auth_input_phone,
            auth_input_code,
            auth_input_pwd,
            auth_btn_row_main,
            auth_btn_row_alt
        });

        // ── Action Handlers ──────────────────────────────────────────────────
        auto handle_open_default = [this, &screen] {
            auto* selected = get_selected_file();
            if (!selected) {
                status_message_ = "Select a file first";
                return;
            }

            std::string fname = selected->name;
            if (is_media_file(fname)) {
                ensure_stream_server();
                std::string url = stream_server_ ? stream_server_->stream_url(fname) : "http://localhost:8080/stream/" + fname;
                status_message_ = "▶ Streaming media: " + fname;
                std::string cmd = std::format("(mpv {} || vlc {} || ffplay {} || {})",
                    escape_shell_arg(url), escape_shell_arg(url), escape_shell_arg(url),
                    get_default_opener_command(url));
                launch_external_async(cmd);
                return;
            }

            status_message_ = "⌛ Opening '" + fname + "' with default application...";
            add_worker([this, fname, &screen] {
                std::error_code ec;
                auto temp_dir = std::filesystem::temp_directory_path(ec) / "televault_open";
                std::filesystem::create_directories(temp_dir, ec);
                auto local_temp = temp_dir / fname;

                VaultOptions opts;
                bool ok = true;
                if (!std::filesystem::exists(local_temp, ec)) {
                    if (demo_mode_ || !vault_) {
                        std::ofstream out(local_temp);
                        out << "TeleVault Demo payload for " << fname << "\n";
                        ok = true;
                    } else {
                        try {
                            ok = vault_->pull(fname, local_temp.string(), opts, nullptr);
                        } catch (...) {
                            ok = false;
                        }
                    }
                }

                post_completion(screen, [this, ok, fname, local_temp] {
                    if (ok) {
                        launch_external_async(get_default_opener_command(local_temp.string()));
                        status_message_ = "✓ Opened '" + fname + "' with default app";
                    } else {
                        status_message_ = "✗ Could not retrieve '" + fname + "' for opening";
                    }
                });
            });
        };

        auto handle_stream = [this] {
            auto* selected = get_selected_file();
            if (!selected) {
                status_message_ = "Select a media file to stream";
                return;
            }
            ensure_stream_server();
            std::string url = stream_server_ ? stream_server_->stream_url(selected->name) : "http://localhost:8080/stream/" + selected->name;
            status_message_ = "▶ Streaming: " + selected->name + " on " + url;
            std::string cmd = std::format("(mpv {} || vlc {} || ffplay {} || {})",
                escape_shell_arg(url), escape_shell_arg(url), escape_shell_arg(url),
                get_default_opener_command(url));
            launch_external_async(cmd);
        };

        auto handle_preview = [this, &screen] {
            auto* selected = get_selected_file();
            if (!selected) {
                status_message_ = "Select a file to preview";
                return;
            }
            preview_state_.set_preview(selected->name, "Fetching preview content...");
            preview_state_.preview_loading = true;
            modal_mode_ = ModalPreview;

            std::string vpath = selected->name;
            add_worker([this, vpath, &screen] {
                if (demo_mode_ || !vault_) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    post_completion(screen, [this, vpath] {
                        preview_state_.preview_loading = false;
                        std::string sample = std::format(
                            "# TeleVault Preview: {}\n\n"
                            "This is a preview of the encrypted file '{}'.\n"
                            "- Type: {}\n"
                            "- Integrity: Blake3 verified\n"
                            "- Compression: Zstandard frame verified\n\n"
                            "```cpp\n"
                            "// TeleVault secure cloud stream\n"
                            "auto vault = tv::TeleVault(client);\n"
                            "vault.read_first_chunk(\"{}\");\n"
                            "```\n",
                            vpath, vpath, is_media_file(vpath) ? "Media stream" : "Encrypted document", vpath);
                        preview_state_.set_preview(vpath, sample);
                    });
                    return;
                }

                VaultOptions opts;
                std::optional<std::vector<uint8_t>> chunk0;
                try {
                    chunk0 = vault_->read_first_chunk(vpath, opts);
                } catch (...) {
                    chunk0 = std::nullopt;
                }

                post_completion(screen, [this, vpath, chunk0] {
                    preview_state_.preview_loading = false;
                    if (!chunk0 || chunk0->empty()) {
                        preview_state_.set_preview(vpath, "Preview unavailable or encrypted. Use Download to decrypt.");
                        return;
                    }
                    const auto& data = *chunk0;
                    size_t preview_len = std::min<size_t>(data.size(), 4096);
                    bool is_ascii = true;
                    for (size_t i = 0; i < preview_len; ++i) {
                        unsigned char uc = static_cast<unsigned char>(data[i]);
                        if (uc == 0 || (!std::isprint(uc) && !std::isspace(uc))) {
                            is_ascii = false;
                            break;
                        }
                    }
                    if (is_ascii) {
                        std::string content(reinterpret_cast<const char*>(data.data()), preview_len);
                        if (data.size() > preview_len) {
                            content += "\n\n... [Truncated: showing first " + format_file_size(preview_len) +
                                       " of " + format_file_size(data.size()) + "]";
                        }
                        preview_state_.set_preview(vpath, content);
                    } else {
                        std::ostringstream hex_ss;
                        hex_ss << "Binary Data (Hex View):\n";
                        for (size_t i = 0; i < std::min<size_t>(data.size(), 512); ++i) {
                            hex_ss << std::hex << std::setw(2) << std::setfill('0')
                                   << static_cast<int>(data[i]) << " ";
                            if ((i + 1) % 16 == 0) hex_ss << "\n";
                        }
                        preview_state_.set_preview(vpath, hex_ss.str());
                    }
                });
            });
        };

        auto handle_share = [this, &share_target_name, &share_link_url] {
            auto* selected = get_selected_file();
            if (!selected) {
                status_message_ = "Select a file to share";
                return;
            }
            ensure_share_server();
            share_target_name = selected->name;
            if (share_server_) {
                share_link_url = share_server_->share_url() + "/" + selected->name + "?token=" + share_server_->token();
            } else {
                share_link_url = "http://localhost:8088/" + selected->name + "?token=demo_token_12345";
            }
            modal_mode_ = ModalShare;
        };

        auto handle_verify = [this, &screen] {
            auto* selected = get_selected_file();
            if (!selected) {
                status_message_ = "Select a file to verify";
                return;
            }
            std::string name = selected->name;
            status_message_ = "⌛ Verifying Blake3 integrity of '" + name + "'...";
            add_worker([this, name, &screen] {
                bool ok = true;
                if (!demo_mode_ && vault_) {
                    try {
                        ok = vault_->verify_file(name);
                    } catch (...) {
                        ok = false;
                    }
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }

                post_completion(screen, [this, ok, name] {
                    if (ok) {
                        status_message_ = "✓ Integrity verified (Blake3 hash valid): " + name;
                    } else {
                        status_message_ = "✗ Integrity check FAILED: " + name;
                    }
                });
            });
        };

        auto handle_sync = [this, &screen] {
            status_message_ = "⌛ Synchronizing vault index with Telegram channel...";
            add_worker([this, &screen] {
                bool ok = true;
                if (!demo_mode_ && vault_) {
                    try {
                        ok = vault_->sync(true);
                    } catch (...) {
                        ok = false;
                    }
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }

                post_completion(screen, [this, ok] {
                    refresh_files();
                    if (ok) {
                        status_message_ = std::format("✓ Synced with Telegram: {} files active", files_.size());
                    } else {
                        status_message_ = "✗ Failed to synchronize with channel";
                    }
                });
            });
        };

        auto handle_restore = [this] {
            auto* selected = get_selected_file();
            if (!selected) {
                status_message_ = "Select a file to restore";
                return;
            }
            if (demo_mode_ || !vault_) {
                for (auto& f : files_) {
                    if (f.name == selected->name) {
                        f.is_trashed = false;
                        break;
                    }
                }
                status_message_ = "✓ Restored '" + selected->name + "' from trash";
                refresh_files();
                return;
            }
            if (vault_->restore_file(selected->name)) {
                status_message_ = "✓ Restored '" + selected->name + "' from trash";
                refresh_files();
            } else {
                status_message_ = "✗ Failed to restore file";
            }
        };

        auto handle_empty_trash = [this] {
            if (demo_mode_ || !vault_) {
                std::erase_if(files_, [](const FileEntry& f) { return f.is_trashed; });
                status_message_ = "✓ Emptied encrypted trash";
                refresh_files();
                return;
            }
            if (vault_->empty_trash()) {
                status_message_ = "✓ Emptied encrypted trash";
                refresh_files();
            } else {
                status_message_ = "✗ Failed to empty trash";
            }
        };

        // ── Sidebar Action Buttons ───────────────────────────────────────────
        auto btn_open_act = Button("⚡ Open (Enter/o)", handle_open_default);
        auto btn_stream_act = Button("▶  Stream (s)", handle_stream);
        auto btn_preview_act = Button("👁  Preview (p)", handle_preview);
        auto btn_upload_act = Button("⬆  Upload (u)", [&] {
            upload_path.clear();
            upload_password.clear();
            upload_state_.progress = 0.0f;
            upload_state_.set_status("");
            upload_state_.running = false;
            modal_mode_ = ModalUpload;
            // F-28: restore the first-open focus state on EVERY
            // open. The modal containers are built once; without
            // this, a reopen inherits the previous session's
            // active child (the button row, where activation
            // happened) and the path input never receives
            // keystrokes — the second modal is silently
            // untypeable until clicked into (QA discrimination,
            // plan-fix F-28).
            upload_input_path->TakeFocus();
        });
        auto btn_download_act = Button("⬇  Download (d)", [&] {
            auto* selected = get_selected_file();
            if (selected) {
                download_dest = selected->name;
                download_password.clear();
                download_state_.progress = 0.0f;
                download_state_.set_status("");
                download_state_.running = false;
                modal_mode_ = ModalDownload;
                download_input_dest->TakeFocus();  // F-28: see btn_upload_act
            } else {
                status_message_ = "Select a file to download";
            }
        });
        auto btn_share_act = Button("🔗 Share Link (l)", handle_share);
        auto btn_verify_act = Button("🛡️  Verify (v)", handle_verify);
        auto btn_delete_act = Button("✕  Delete (x)", [&] {
            auto* selected = get_selected_file();
            if (selected) {
                delete_target_name = selected->name;
                delete_permanent = (current_tab_ == ViewTabTrash);
                modal_mode_ = ModalDeleteConfirm;
                btn_delete_confirm->TakeFocus();  // F-28: first-open state
            } else {
                status_message_ = "Select a file to delete";
            }
        });
        auto btn_sync_act = Button("↻  Sync (F5)", handle_sync);
        auto btn_auth_act = Button("🔑  Auth / Account (a)", [&] {
            modal_mode_ = ModalAuth;
            auth_input_phone->TakeFocus();  // F-28: first-open state
        });
        auto btn_help_act = Button("?  Help (?)", [&] { modal_mode_ = ModalHelp; });
        auto btn_quit_act = Button("⏻  Quit (q)", [&] { screen.Exit(); });

        auto sidebar_container = Container::Vertical({
            tab_selector,
            category_selector,
            btn_open_act,
            btn_stream_act,
            btn_preview_act,
            btn_download_act,
            btn_upload_act,
            btn_share_act,
            btn_verify_act,
            btn_delete_act,
            btn_sync_act,
            btn_auth_act,
            btn_help_act,
            btn_quit_act,
        });

        // ── Custom Interactive Table ─────────────────────────────────────────
        auto table_comp = std::make_shared<FileTableComponent>(
            files_,
            filtered_indices_,
            selected_index_,
            [&](int /*idx*/) {
                // selection changed
            },
            handle_open_default,
            [&](ActiveFocusArea area) {
                focus_area_ = area;
                if (area == ActiveFocusArea::Sidebar) {
                    sidebar_container->TakeFocus();
                }
            }
        );
        file_table_component_ = table_comp;

        // ── Main Horizontal Split ────────────────────────────────────────────
        auto main_layout_container = Container::Horizontal({
            sidebar_container,
            Container::Vertical({
                search_component,
                table_comp
            })
        });

        // ── F-29: product-owned Tab traversal for the input modals ──────
        // QA's discrimination (plan-fix F-29) measured stock FTXUI
        // container traversal intermittently NOT converting Tab into
        // focus movement at the checkbox transitions (~22% of first
        // opens, permanent for that modal session; activation-given-
        // focus is 100%). The product therefore drives Tab itself:
        // a CatchEvent inside each input modal's Renderer advances
        // focus through a fixed order via TakeFocus() (the primitive
        // F-28 proved on this tree). At the last stop (the button
        // row) the event falls through to the row's own intra-button
        // movement, exactly as stock; TabReverse mirrors; every
        // other event is untouched. The wrapper sits inside the
        // modal's Renderer, so it sees events only while that modal
        // is the active tab.
        auto make_tab_nav = [](Component container, std::vector<Component> order) {
            return CatchEvent(container, [container, order](Event event) {
                if (event != Event::Tab && event != Event::TabReverse) {
                    return false;
                }
                auto active = container->ActiveChild();
                if (!active) return false;
                int idx = -1;
                for (int i = 0; i < static_cast<int>(order.size()); ++i) {
                    if (order[i].get() == active.get()) {
                        idx = i;
                        break;
                    }
                }
                if (idx < 0) return false;
                if (event == Event::Tab) {
                    if (idx == static_cast<int>(order.size()) - 1) {
                        return false;  // button row: fall through
                    }
                    order[idx + 1]->TakeFocus();
                    return true;
                }
                if (idx == 0) return false;
                order[idx - 1]->TakeFocus();
                return true;
            });
        };
        auto upload_tab_nav = make_tab_nav(upload_container, {
            upload_input_path, upload_input_pwd, upload_cb_encrypt,
            upload_cb_compress, upload_btn_row});
        auto download_tab_nav = make_tab_nav(download_container, {
            download_input_dest, download_input_pwd, download_btn_row});

        // ── Modal Renderers ──────────────────────────────────────────────────
        auto upload_modal_renderer = Renderer(upload_tab_nav, [&] {
            bool running = upload_state_.running;
            auto progress_gauge = running ? gauge(upload_state_.progress.load()) | color(Color::Green) : text("");
            std::string status = upload_state_.get_status();
            return vbox({
                text("⬆  Upload & Encrypt File to Vault") | bold | color(Color::Cyan),
                separator(),
                text("Local file path:"),
                upload_input_path->Render() | borderLight,
                text("Optional encryption password:"),
                upload_input_pwd->Render() | borderLight,
                upload_cb_encrypt->Render(),
                upload_cb_compress->Render(),
                separator(),
                running ? vbox({
                    text(status) | color(Color::Yellow),
                    progress_gauge
                }) : text(status) | color(status.starts_with("Error") ? Color::Red : Color::Green),
                upload_btn_row->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 55) | bgcolor(Color::RGB(20, 24, 32));
        });

        auto download_modal_renderer = Renderer(download_tab_nav, [&] {
            auto* selected = get_selected_file();
            std::string file_info_hdr = selected ? std::format("Target: {} ({})", selected->name, format_file_size(selected->size)) : "No file selected";
            bool running = download_state_.running;
            auto progress_gauge = running ? gauge(download_state_.progress.load()) | color(Color::Green) : text("");
            std::string status = download_state_.get_status();
            return vbox({
                text("⬇  Download & Decrypt File") | bold | color(Color::Cyan),
                separator(),
                text(file_info_hdr) | color(Color::White),
                separator(),
                text("Destination path on local filesystem:"),
                download_input_dest->Render() | borderLight,
                text("Decryption Password:"),
                download_input_pwd->Render() | borderLight,
                separator(),
                running ? vbox({
                    text(status) | color(Color::Yellow),
                    progress_gauge
                }) : text(status) | color(status.starts_with("Error") ? Color::Red : Color::Green),
                download_btn_row->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 55) | bgcolor(Color::RGB(20, 24, 32));
        });

        auto delete_modal_renderer = Renderer(delete_container, [&] {
            std::string prompt = delete_permanent
                ? std::format("Permanently delete '{}' and purge all chunks from Telegram?", delete_target_name)
                : std::format("Move '{}' to encrypted trash?", delete_target_name);
            return vbox({
                text(delete_permanent ? "✕  Confirm Permanent Purge" : "🗑️  Move to Trash") | bold | color(Color::Red),
                separator(),
                text(prompt) | color(Color::White),
                separator(),
                delete_container->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 50) | bgcolor(Color::RGB(32, 16, 16));
        });

        auto preview_modal_renderer = Renderer(btn_preview_close, [&] {
            auto [title, content] = preview_state_.get_preview();
            bool is_md = title.ends_with(".md") || title.ends_with(".markdown");
            Elements preview_elements;
            std::istringstream stream(content);
            std::string line;
            int count = 0;
            while (std::getline(stream, line) && count < 25) {
                // Sanitize non-printable control characters
                for (char& c : line) {
                    if (static_cast<unsigned char>(c) < 32 && c != '\t') c = ' ';
                }
                if (is_md) {
                    if (line.starts_with("# ")) {
                        preview_elements.push_back(text("  " + line.substr(2)) | bold | color(Color::CyanLight));
                    } else if (line.starts_with("## ")) {
                        preview_elements.push_back(text("   " + line.substr(3)) | bold | color(Color::YellowLight));
                    } else if (line.starts_with("### ")) {
                        preview_elements.push_back(text("    " + line.substr(4)) | bold | color(Color::GreenLight));
                    } else if (line.starts_with("- ") || line.starts_with("* ")) {
                        preview_elements.push_back(text("  • " + line.substr(2)) | color(Color::White));
                    } else if (line.starts_with("> ")) {
                        preview_elements.push_back(text("  │ " + line.substr(2)) | dim | color(Color::GrayLight));
                    } else if (line.starts_with("```")) {
                        preview_elements.push_back(text(line) | color(Color::MagentaLight));
                    } else {
                        preview_elements.push_back(text(line) | color(Color::White));
                    }
                } else {
                    preview_elements.push_back(
                        hbox({
                            text(std::format("{:>3} │ ", count + 1)) | color(Color::GrayLight),
                            text(line) | color(Color::White)
                        })
                    );
                }
                count++;
            }

            return vbox({
                hbox({
                    text(std::format("👁  Preview: {}", title)) | bold | color(Color::Cyan),
                    filler(),
                    text(preview_state_.preview_loading ? "⌛ Loading..." : "") | color(Color::Yellow)
                }),
                separator(),
                vbox(std::move(preview_elements)) | size(HEIGHT, GREATER_THAN, 8) | size(HEIGHT, LESS_THAN, 20),
                separator(),
                btn_preview_close->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 65) | bgcolor(Color::RGB(20, 24, 32));
        });

        auto share_modal_renderer = Renderer(btn_share_close, [&] {
            return vbox({
                text("🔗 Ephemeral Share Link Generated") | bold | color(Color::Green),
                separator(),
                text(std::format("File: {}", share_target_name)) | color(Color::White),
                text("Direct Download URL (temporary token):") | color(Color::GrayLight),
                text("  " + share_link_url) | bold | color(Color::Cyan) | borderLight,
                text("Open in browser or copy URL to download without Telegram account.") | color(Color::GrayLight),
                separator(),
                btn_share_close->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 60) | bgcolor(Color::RGB(20, 24, 32));
        });

        auto help_modal_renderer = Renderer(btn_help_close, [&] {
            return vbox({
                text("TeleVault TUI - Keybindings & Features") | bold | color(Color::Cyan),
                separator(),
                hbox({text("  [Enter / o] ") | bold | color(Color::Yellow), text("Open file in OS default application (or media player)")}),
                hbox({text("  [s]         ") | bold | color(Color::Yellow), text("Stream media via HTTP Range (mpv/vlc/ffplay)")}),
                hbox({text("  [p]         ") | bold | color(Color::Yellow), text("Instant text, code, or hex preview modal")}),
                hbox({text("  [d]         ") | bold | color(Color::Yellow), text("Download file from vault with decryption")}),
                hbox({text("  [u]         ") | bold | color(Color::Yellow), text("Upload & encrypt local file into vault")}),
                hbox({text("  [l]         ") | bold | color(Color::Yellow), text("Generate direct ephemeral share link")}),
                hbox({text("  [v]         ") | bold | color(Color::Yellow), text("Verify Blake3 cryptographic hash integrity")}),
                hbox({text("  [x / Del]   ") | bold | color(Color::Yellow), text("Move file to trash (or purge if in Trash view)")}),
                hbox({text("  [r]         ") | bold | color(Color::Yellow), text("Restore file (in Trash view)")}),
                hbox({text("  [F5 / R]    ") | bold | color(Color::Yellow), text("Sync index with Telegram channel")}),
                hbox({text("  [a / A]     ") | bold | color(Color::Yellow), text("Account / Authentication modal")}),
                hbox({text("  [/]         ") | bold | color(Color::Yellow), text("Focus search filter bar")}),
                hbox({text("  [Tab]       ") | bold | color(Color::Yellow), text("Cycle focus between Sidebar, Search, and File Table")}),
                hbox({text("  [↑ / ↓]     ") | bold | color(Color::Yellow), text("Navigate rows (also j/k, PgUp/PgDn, Home/End)")}),
                hbox({text("  [1, 2, 3]   ") | bold | color(Color::Yellow), text("Switch tabs: [1] Files, [2] Trash, [3] Stats")}),
                hbox({text("  [Esc]       ") | bold | color(Color::Yellow), text("Close active modal or unfocus search")}),
                hbox({text("  [q / Ctrl+C]") | bold | color(Color::Yellow), text("Quit TeleVault TUI cleanly")}),
                separator(),
                btn_help_close->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 60) | bgcolor(Color::RGB(20, 24, 32));
        });

        auto auth_modal_renderer = Renderer(auth_container, [&] {
            return vbox({
                text(" 🛡️  TeleVault Authentication & Access ") | bold | color(Color::Cyan),
                separator(),
                text("Connect Telegram account or switch to Demo mode:") | color(Color::White),
                text("Phone Number:"),
                auth_input_phone->Render() | borderLight,
                text("Confirmation Code (if sent):"),
                auth_input_code->Render() | borderLight,
                text("2FA Cloud Password (optional):"),
                auth_input_pwd->Render() | borderLight,
                separator(),
                auth_btn_row_main->Render(),
                separator(),
                text(auth_status) | color(auth_in_progress ? Color::Yellow : Color::GrayLight),
                separator(),
                auth_btn_row_alt->Render()
            }) | borderRounded | size(WIDTH, GREATER_THAN, 60) | bgcolor(Color::RGB(20, 24, 32));
        });

        // ── Main View Renderer ───────────────────────────────────────────────
        auto main_renderer = Renderer(main_layout_container, [&] {
            auto term_dim = Terminal::Size();
            // Fallback for very small terminal sizes (e.g. 20x6).
            // F-22b: the threshold is 48x12 — at 40x10 the old guard let a
            // collapsed, zero-row layout render; the guard message is the
            // honest small-terminal state.
            if (term_dim.dimx < 48 || term_dim.dimy < 12) {
                return vbox({
                    filler(),
                    text(" TeleVault TUI ") | bold | color(Color::Cyan) | center,
                    text(std::format("Terminal too small ({}x{})", term_dim.dimx, term_dim.dimy)) | color(Color::Yellow) | center,
                    text("Resize terminal to at least 48x12") | color(Color::GrayLight) | center,
                    text("[q] Quit") | color(Color::White) | center,
                    filler()
                }) | borderRounded;
            }

            // Check if tab changed
            if (active_tab_index != static_cast<int>(current_tab_)) {
                current_tab_ = static_cast<ViewTab>(active_tab_index);
                refresh_files();
            }
            if (active_category_index != static_cast<int>(current_category_)) {
                current_category_ = static_cast<FileFilterCategory>(active_category_index);
                apply_filter();
            }

            std::string conn_label = demo_mode_ ? " ○ Offline / Demo Mode " : (vault_ ? " ● MTProto Connected " : " △ Auth Required ");
            auto conn_color = demo_mode_ ? Color::Yellow : (vault_ ? Color::Green : Color::Red);

            // Header Banner
            auto header_elem = hbox({
                text(" 🛡️  TELEVAULT v4.0.3 ") | bold | color(Color::Cyan),
                text("│ Secure Telegram Cloud Vault (C++23) ") | color(Color::GrayLight),
                filler(),
                tab_selector->Render() | bold,
                filler(),
                text(conn_label) | color(conn_color) | bold,
            }) | bgcolor(Color::RGB(16, 20, 28));

            // Sidebar Element
            auto stats_widget = vbox({
                text(" Storage Summary ") | bold | color(Color::Cyan),
                separator(),
                hbox({text("Files:  ") | color(Color::GrayLight), text(std::to_string(files_.size())) | bold | color(Color::White)}),
                hbox({text("Size:   ") | color(Color::GrayLight), text(format_file_size(total_bytes_)) | bold | color(Color::Green)}),
                hbox({text("Match:  ") | color(Color::GrayLight), text(std::to_string(filtered_indices_.size())) | bold | color(Color::Yellow)}),
                hbox({text("Cipher: ") | color(Color::GrayLight), text("AES-256-GCM") | color(Color::Green)}),
            }) | borderLight;

            int sidebar_w = std::min(25, std::max(18, term_dim.dimx / 4));
            auto sidebar_elem = vbox({
                text(" Quick Filters ") | bold | color(Color::Cyan),
                category_selector->Render(),
                separator(),
                text(" Operations ") | bold | color(Color::Cyan),
                btn_open_act->Render(),
                btn_stream_act->Render(),
                btn_preview_act->Render(),
                btn_download_act->Render(),
                btn_upload_act->Render(),
                btn_share_act->Render(),
                btn_verify_act->Render(),
                btn_delete_act->Render(),
                separator(),
                btn_sync_act->Render(),
                btn_auth_act->Render(),
                btn_help_act->Render(),
                btn_quit_act->Render(),
                filler(),
                stats_widget
            }) | size(WIDTH, EQUAL, sidebar_w) | bgcolor(Color::RGB(18, 22, 30));

            // Selected Item Detail Inspector
            Element detail_box;
            auto* selected_file = get_selected_file();
            int inspector_h = (term_dim.dimy < 22) ? 3 : 5;
            if (selected_file) {
                std::string hash_disp = selected_file->hash.empty() ? "(none)" : selected_file->hash;
                std::string cat_name = is_media_file(selected_file->name) ? "Media" : "Doc/Binary";
                std::string action_hints = (current_tab_ == ViewTabTrash)
                    ? "[r] Restore  [x] Purge  [E] Empty Trash"
                    : "[Enter] Open  [p] Preview  [s] Stream  [d] Download  [v] Verify  [x] Trash";

                if (inspector_h >= 5) {
                    detail_box = vbox({
                        hbox({
                            text(" File Inspector: ") | bold | color(Color::Cyan),
                            text(selected_file->name) | bold | color(Color::White),
                            filler(),
                            text(cat_name) | color(Color::Yellow)
                        }),
                        separator(),
                        hbox({
                            text("ID: ") | color(Color::GrayLight),
                            text(selected_file->id) | color(Color::White),
                            text("  │  Blake3: ") | color(Color::GrayLight),
                            text(hash_disp) | color(Color::Yellow),
                            text("  │  Size: ") | color(Color::GrayLight),
                            text(format_file_size(selected_file->size)) | bold | color(Color::Green),
                            text("  │  Chunks: ") | color(Color::GrayLight),
                            text(std::to_string(selected_file->chunk_count)) | color(Color::White),
                        }),
                        hbox({
                            text("Shortcuts: ") | color(Color::Cyan),
                            text(action_hints) | color(Color::GrayLight)
                        })
                    }) | borderLight | size(HEIGHT, EQUAL, 5);
                } else {
                    detail_box = vbox({
                        hbox({
                            text(" " + selected_file->name) | bold | color(Color::White),
                            text(" (" + format_file_size(selected_file->size) + ")") | color(Color::Green),
                            filler(),
                            text(action_hints) | color(Color::GrayLight)
                        })
                    }) | borderLight | size(HEIGHT, EQUAL, 3);
                }
            } else {
                detail_box = vbox({
                    text("No file selected. Use arrow keys or click to select.") | color(Color::GrayLight)
                }) | borderLight | size(HEIGHT, EQUAL, 3);
            }

            // Center Panel (Search + Table + Inspector)
            auto center_panel = vbox({
                hbox({
                    text(" Filter: ") | bold | color(Color::Yellow),
                    search_component->Render() | flex,
                    text(std::format(" [{}/{} items] ", filtered_indices_.size(), files_.size())) | color(Color::GrayLight),
                }) | borderLight,
                table_comp->Render(),
                detail_box
            }) | flex;

            // Footer Status Bar
            auto footer_elem = hbox({
                text(" Status: ") | bold | color(Color::Cyan),
                text(status_message_) | color(Color::White) | bold,
                filler(),
                text("[Tab] Focus  [o/Enter] Open  [/] Search  [a] Auth  [?] Help  [q] Quit ") | color(Color::GrayLight),
            }) | bgcolor(Color::RGB(16, 20, 28));

            return vbox({
                header_elem,
                hbox({
                    sidebar_elem,
                    center_panel
                }) | flex,
                footer_elem
            });
        });

        // ── Modal Switcher ───────────────────────────────────────────────────
        auto modal_container = Container::Tab({
            main_renderer,
            upload_modal_renderer,
            download_modal_renderer,
            preview_modal_renderer,
            delete_modal_renderer,
            share_modal_renderer,
            help_modal_renderer,
            auth_modal_renderer
        }, &modal_mode_);

        // ── Top Event Handler (Global Shortcuts & Focus Cycling) ─────────────
        auto top_component = CatchEvent(modal_container, [&](Event event) {
            // Global exit: Ctrl+C
            if (event == Event::Special({3}) || event == Event::Character(static_cast<char>(3))) {
                screen.Exit();
                return true;
            }

            // Modal active handling
            if (modal_mode_ != ModalNone) {
                if (event == Event::Escape || event.input() == "\x1b" || event.input() == "\x1b\x1b") {
                    if (!upload_state_.running && !download_state_.running) {
                        modal_mode_ = ModalNone;
                        return true;
                    }
                }
                // F-30: no 'q' handling here. Characters inside a modal
                // belong to the modal's components — a path or password
                // containing 'q' must not quit the application. Escape
                // above is the modal's close.
                return false;
            }

            // Global Keybindings in Main view
            // F-30: 'q' quits only when not typing in the search box —
            // the same guard the single-key shortcuts below already carry.
            if (focus_area_ != ActiveFocusArea::Search &&
                (event == Event::Character('q') || event == Event::Character('Q'))) {
                screen.Exit();
                return true;
            }
            if (event == Event::F5 || event == Event::Character('R')) {
                handle_sync();
                return true;
            }
            if (event == Event::Character('1')) {
                active_tab_index = 0;
                current_tab_ = ViewTabFiles;
                refresh_files();
                return true;
            }
            if (event == Event::Character('2')) {
                active_tab_index = 1;
                current_tab_ = ViewTabTrash;
                refresh_files();
                return true;
            }
            if (event == Event::Character('3')) {
                active_tab_index = 2;
                current_tab_ = ViewTabStats;
                refresh_files();
                return true;
            }
            if (event == Event::Character('?') || event == Event::F1) {
                modal_mode_ = ModalHelp;
                return true;
            }
            if (event == Event::Character('a') || event == Event::Character('A')) {
                modal_mode_ = ModalAuth;
                auth_input_phone->TakeFocus();  // F-28: first-open state
                return true;
            }
            if (event == Event::Character('/')) {
                search_component->TakeFocus();
                focus_area_ = ActiveFocusArea::Search;
                return true;
            }
            if (event == Event::Escape) {
                if (!search_query_.empty()) {
                    search_query_.clear();
                    apply_filter();
                }
                table_comp->TakeFocus();
                focus_area_ = ActiveFocusArea::FileTable;
                return true;
            }
            if (event == Event::Tab) {
                if (focus_area_ == ActiveFocusArea::Sidebar) {
                    search_component->TakeFocus();
                    focus_area_ = ActiveFocusArea::Search;
                } else if (focus_area_ == ActiveFocusArea::Search) {
                    table_comp->TakeFocus();
                    focus_area_ = ActiveFocusArea::FileTable;
                } else {
                    sidebar_container->TakeFocus();
                    focus_area_ = ActiveFocusArea::Sidebar;
                }
                return true;
            }

            // Shortcuts when not typing in search box
            if (focus_area_ != ActiveFocusArea::Search) {
                if (event == Event::Character('o') || event == Event::Character('O')) {
                    handle_open_default();
                    return true;
                }
                if (event == Event::Character('s') || event == Event::Character('S')) {
                    handle_stream();
                    return true;
                }
                if (event == Event::Character('p') || event == Event::Character('P')) {
                    handle_preview();
                    return true;
                }
                if (event == Event::Character('l')) {
                    handle_share();
                    return true;
                }
                if (event == Event::Character('v') || event == Event::Character('V')) {
                    handle_verify();
                    return true;
                }
                if (event == Event::Character('u') || event == Event::Character('U')) {
                    upload_path.clear();
                    upload_password.clear();
                    upload_state_.progress = 0.0f;
                    upload_state_.set_status("");
                    upload_state_.running = false;
                    modal_mode_ = ModalUpload;
                    upload_input_path->TakeFocus();  // F-28: see btn_upload_act
                    return true;
                }
                if (event == Event::Character('d') || event == Event::Character('D')) {
                    auto* selected = get_selected_file();
                    if (selected) {
                        download_dest = selected->name;
                        download_password.clear();
                        download_state_.progress = 0.0f;
                        download_state_.set_status("");
                        download_state_.running = false;
                        modal_mode_ = ModalDownload;
                        download_input_dest->TakeFocus();  // F-28: see btn_upload_act
                    } else {
                        status_message_ = "Select a file to download";
                    }
                    return true;
                }
                if (event == Event::Character('x') || event == Event::Character('X') || event == Event::Delete) {
                    auto* selected = get_selected_file();
                    if (selected) {
                        delete_target_name = selected->name;
                        delete_permanent = (current_tab_ == ViewTabTrash);
                        modal_mode_ = ModalDeleteConfirm;
                        btn_delete_confirm->TakeFocus();  // F-28: first-open state
                    }
                    return true;
                }
                if (current_tab_ == ViewTabTrash) {
                    if (event == Event::Character('r')) {
                        handle_restore();
                        return true;
                    }
                    if (event == Event::Character('E')) {
                        handle_empty_trash();
                        return true;
                    }
                }
            }

            return false;
        });

        screen.Loop(top_component);
        screen_ptr_ = nullptr;
        g_active_tui_screen.store(nullptr);
    }

private:
    void ensure_stream_server() {
        if (!stream_server_ && vault_) {
            try {
                stream_server_ = std::make_unique<StreamServer>(*vault_);
                StreamOptions s_opts;
                s_opts.port = 8080;
                stream_server_->start(s_opts, false);
            } catch (...) {
                stream_server_.reset();
            }
        }
    }

    void ensure_share_server() {
        if (!share_server_ && vault_) {
            try {
                share_server_ = std::make_unique<ShareServer>(*vault_);
                ShareOptions sh_opts;
                sh_opts.port = 8088;
                share_server_->start(sh_opts, false);
            } catch (...) {
                share_server_.reset();
            }
        }
    }

    void refresh_files() {
        if (demo_mode_) {
            // Keep demo files active
            total_bytes_ = 0;
            for (const auto& file : files_) {
                if (current_tab_ == ViewTabTrash) {
                    if (file.is_trashed) total_bytes_ += file.size;
                } else {
                    if (!file.is_trashed) total_bytes_ += file.size;
                }
            }
            apply_filter();
            return;
        }

        if (!vault_) {
            files_.clear();
            total_bytes_ = 0;
            apply_filter();
            return;
        }

        try {
            if (current_tab_ == ViewTabTrash) {
                files_ = vault_->list_trash();
            } else {
                files_ = vault_->list_files();
            }
        } catch (...) {
            files_.clear();
        }

        total_bytes_ = 0;
        for (const auto& file : files_) {
            total_bytes_ += file.size;
        }
        apply_filter();
    }

    void apply_filter() {
        filtered_indices_ = filter_file_indices_categorized(
            files_, search_query_, current_category_);

        if (filtered_indices_.empty()) {
            selected_index_ = 0;
        } else {
            selected_index_ = std::clamp<int>(
                selected_index_, 0, static_cast<int>(filtered_indices_.size()) - 1);
        }
        if (file_table_component_) {
            file_table_component_->reset_scroll();
        }
    }

    const FileEntry* get_selected_file() const {
        if (filtered_indices_.empty() || selected_index_ < 0 ||
            selected_index_ >= static_cast<int>(filtered_indices_.size())) {
            return nullptr;
        }
        int file_idx = filtered_indices_[selected_index_];
        if (file_idx >= 0 && file_idx < static_cast<int>(files_.size())) {
            return &files_[file_idx];
        }
        return nullptr;
    }

    AppContext* ctx_{nullptr};
    TeleVault* vault_{nullptr};
    bool demo_mode_{false};
    ftxui::ScreenInteractive* screen_ptr_{nullptr};
    std::shared_ptr<FileTableComponent> file_table_component_;
    std::vector<FileEntry> files_;
    std::vector<int> filtered_indices_;
    int selected_index_{0};
    uint64_t total_bytes_{0};
    std::string search_query_;
    std::string status_message_{"Ready - Welcome to TeleVault"};
    int modal_mode_{ModalNone};
    ViewTab current_tab_{ViewTabFiles};
    FileFilterCategory current_category_{FileFilterCategory::All};
    ActiveFocusArea focus_area_{ActiveFocusArea::FileTable};

    AsyncState upload_state_;
    AsyncState download_state_;
    AsyncState preview_state_;

    std::vector<std::thread> workers_;
    std::mutex workers_mutex_;
    std::unique_ptr<StreamServer> stream_server_;
    std::unique_ptr<ShareServer> share_server_;
};

TUI::TUI(TeleVault& vault) : impl_(std::make_unique<Impl>(vault)) {}
TUI::TUI(AppContext& ctx, bool demo_mode) : impl_(std::make_unique<Impl>(ctx, demo_mode)) {}
TUI::~TUI() = default;

void TUI::run() {
    if (impl_) {
        impl_->run();
    }
}

} // namespace tv

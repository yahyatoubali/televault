#include <iostream>
#include <cstdlib>
#include <csignal>
#include <atomic>
#include <CLI/CLI.hpp>
#include <spdlog/spdlog.h>

#include "util/logging.hpp"
#include "util/config.hpp"
#include "util/shutdown.hpp"
#include "cmdline/cli.hpp"
#include "core/app_context.hpp"

using namespace tv;

namespace {
    AppContext* g_app_ctx{};

    void signal_handler(int sig) {
        if (sig == SIGINT || sig == SIGTERM) {
            // tv::g_shutdown (util/shutdown.hpp, defined in tv_core):
            // the Telegram client's sync waits poll it and abort
            // promptly (F-23). Before F-23 the flag lived here and
            // was read nowhere else in the tree.
            tv::g_shutdown.store(true, std::memory_order_relaxed);
        }
    }
}

int main(int argc, char** argv) {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    auto& cfg = ConfigManager::instance();
    cfg.load();

    bool has_debug = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--debug") {
            has_debug = true;
            break;
        }
    }
    Logging::setup(cfg.data_dir(), has_debug ? "debug" : "info");

    AppContext app_ctx;
    g_app_ctx = &app_ctx;
    app_ctx.initialize();

    spdlog::info("TeleVault v{} starting", TELEVAULT_VERSION);

    CLI::App app{"TeleVault — Encrypted cloud storage on Telegram channels"};
    app.set_version_flag("-V,--version", std::string("TeleVault v") + TELEVAULT_VERSION);
    app.require_subcommand(0, 1);

    // Global options
    bool verbose{};
    app.add_flag("-v,--verbose", verbose, "Verbose output");
    app.add_flag("--debug", [](int64_t count) {
        if (count > 0) Logging::set_level("debug");
    }, "Debug logging");

    // ── Build CLI ─────────────────────────────────────────────────────
    build_cli(app, app_ctx);

    // ── Parse ─────────────────────────────────────────────────────────
    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        app_ctx.shutdown();
        return app.exit(e);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        app_ctx.shutdown();
        return 1;
    }

    app_ctx.shutdown();
    return 0;
}

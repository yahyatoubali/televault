#pragma once

#include <CLI/CLI.hpp>

namespace tv {

struct AppContext;

// F-17: result_out receives the invoked subcommand's exit code
// (0 success, 1 operational failure). Usage errors never reach here —
// they exit through main's ParseError mapping as 2.
void build_cli(CLI::App& app, AppContext& ctx, int& result_out);

} // namespace tv

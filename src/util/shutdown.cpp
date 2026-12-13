#include "shutdown.hpp"

namespace tv {

// See shutdown.hpp for why the definition lives in tv_core.
std::atomic<bool> g_shutdown{false};

}  // namespace tv

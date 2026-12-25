#pragma once

#include <atomic>

namespace tv {

// Process-wide shutdown request flag (F-23). Set by main.cpp's
// SIGINT/SIGTERM handler; read by the Telegram client's sync-wait
// loops (send_query_sync, wait_for_send, the download-completion
// wait, the FLOOD_WAIT backoff) so a signal aborts a stalled wait
// promptly instead of at its full timeout.
//
// The definition lives in shutdown.cpp inside tv_core — NOT in
// main.cpp — because test binaries link tv_app/tv_core but never
// the executable TU; an extern defined there would be undefined
// at test link time.
extern std::atomic<bool> g_shutdown;

inline bool shutdown_requested() {
    return g_shutdown.load(std::memory_order_relaxed);
}

}  // namespace tv

#pragma once

#include <string>

namespace tv {

// Renders `text` as a terminal QR code (double-width blocks with a quiet
// zone). Throws std::runtime_error when the payload does not fit.
[[nodiscard]] std::string render_qr_ansi(const std::string& text);

// Prints the Telegram "Link Desktop Device" panel: instructions, the QR
// graphic and the raw link fallback. Never throws (falls back to the
// link alone when encoding fails), so login always shows *something*.
// The text link is a live credential while pending: it is masked by
// default and revealed only when the user presses Enter (F-9/F-26).
void print_login_qr(const std::string& link) noexcept;

// F-26: marks the QR login as no longer pending. The Enter-to-reveal
// reader polls this flag in ~200 ms slices and consumes stdin ONLY
// while it is set, exiting within one poll interval of it clearing —
// so a code typed at a later prompt (e.g. the fallback code prompt
// after QR expiry) is never swallowed by the reveal reader. Called by
// the client's auth-state handler on every state that is not
// WaitOtherDeviceConfirmation.
void set_qr_link_pending(bool pending) noexcept;

} // namespace tv

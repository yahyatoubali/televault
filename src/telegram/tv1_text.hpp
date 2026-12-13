#pragma once

#include <cstddef>
#include <string>

namespace tv {

// F-20: hard ceiling on __TV1__ decoded output. The decode runs
// on whatever a channel contains, unauthenticated, before any
// password exists — without a ceiling a crafted __TV1__ message
// is a zlib bomb. 4 MiB is far above the largest legitimate
// producer (the vault index JSON, sent via maybe_compress at
// ~30 bytes per file entry — the ceiling corresponds to roughly
// 140k files; metadata JSONs are KBs).
inline constexpr std::size_t MAX_TV1_DECODED_SIZE = 4 * 1024 * 1024;

// Decode a __TV1__ text (base64 + zlib inflate). Returns the
// decoded text on success. On ANY failure — not a __TV1__ text,
// bad base64, bad zlib stream, or decoded output exceeding
// MAX_TV1_DECODED_SIZE — returns the input unchanged: the
// established failure convention for this decode (the message is
// treated as opaque text, never truncated — a truncated index
// JSON would be worse than an undecodable one).
std::string decode_tv1(const std::string& raw);

} // namespace tv

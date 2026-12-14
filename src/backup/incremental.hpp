#pragma once

#include "../core/vault.hpp"

#include <cstdint>
#include <string>

namespace tv {

// F-14b: the incremental-snapshot "unchanged" decision, as a pure
// predicate. A vault entry counts as unchanged only on evidence:
// same name (the caller looks the entry up by name), same size,
// and the same Blake3 hash as the local file. Name alone — the
// pre-F-14b rule — silently referenced changed files and lost
// their new contents.
//
// The caller computes the local hash only when the sizes already
// match (a size mismatch is changed by definition, no hashing
// needed); this predicate is the final comparison once a hash
// exists. An empty entry (no existing file) or an entry without
// a recorded hash can never prove "unchanged".
[[nodiscard]] inline bool snapshot_file_unchanged(const FileEntry& existing,
                                                  uint64_t local_size,
                                                  const std::string& local_hash) {
    return !existing.name.empty() && !existing.hash.empty() &&
           existing.size == local_size && existing.hash == local_hash;
}

} // namespace tv

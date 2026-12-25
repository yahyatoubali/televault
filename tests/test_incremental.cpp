// F-14b — the incremental unchanged-decision predicate.
//
// Name-only matching was the pre-fix rule; these cases pin the
// stricter evidence-based rule: name + size + Blake3 hash must
// all match before an incremental snapshot may reference the
// existing vault entry instead of uploading.

#include <gtest/gtest.h>

#include "../src/backup/incremental.hpp"

namespace {

tv::FileEntry entry(const std::string& name, uint64_t size, const std::string& hash) {
    tv::FileEntry e;
    e.name = name;
    e.size = size;
    e.hash = hash;
    return e;
}

TEST(IncrementalDecision, SameNameSizeAndHashIsUnchanged) {
    EXPECT_TRUE(tv::snapshot_file_unchanged(entry("a.txt", 5, "abc123"), 5, "abc123"));
}

TEST(IncrementalDecision, SameNameDifferentSizeIsChanged) {
    EXPECT_FALSE(tv::snapshot_file_unchanged(entry("a.txt", 5, "abc123"), 6, "abc123"));
}

TEST(IncrementalDecision, SameNameAndSizeDifferentHashIsChanged) {
    EXPECT_FALSE(tv::snapshot_file_unchanged(entry("a.txt", 5, "abc123"), 5, "def456"));
}

TEST(IncrementalDecision, NoExistingEntryIsChanged) {
    EXPECT_FALSE(tv::snapshot_file_unchanged(tv::FileEntry{}, 5, "abc123"));
}

TEST(IncrementalDecision, ExistingEntryWithoutHashCannotProveUnchanged) {
    EXPECT_FALSE(tv::snapshot_file_unchanged(entry("a.txt", 5, ""), 5, "abc123"));
}

} // namespace

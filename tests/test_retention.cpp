// F-14a — true GFS retention selection.
//
// The function under test is pure: every case uses a fixed `now`
// and hand-computed UTC buckets. Unless a case says otherwise,
// `now` is Monday 2026-06-15 12:00 UTC.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <set>
#include <string>
#include <vector>

#include "../src/models/retention.hpp"

namespace {

using namespace std::chrono;

system_clock::time_point utc(int y, unsigned m, unsigned d, int hour = 10,
                             int minute = 0, int second = 0) {
    return sys_days{year{y} / month{m} / day{d}} + hours{hour} + minutes{minute} +
           seconds{second};
}

std::set<std::string> as_set(const std::vector<std::string>& values) {
    return {values.begin(), values.end()};
}

tv::RetentionPolicy policy(int daily, int weekly, int monthly) {
    tv::RetentionPolicy p;
    p.keep_daily = daily;
    p.keep_weekly = weekly;
    p.keep_monthly = monthly;
    p.keep_all = false;
    return p;
}

TEST(Retention, ThirtyDailySnapshotsHandComputedGfs) {
    const auto now = utc(2026, 6, 15, 12);
    std::vector<tv::SnapshotSummary> snaps;
    for (int age = 29; age >= 0; --age) {
        snaps.push_back({std::format("age-{:02}", age), now - days{age} - hours{2}});
    }

    auto deleted = tv::select_snapshots_to_delete(snaps, policy(7, 4, 6), now);

    // Keep:
    //  - daily, last 7 UTC days: ages 0..6
    //  - weekly, ISO weeks starting Jun 15, Jun 8, Jun 1, May 25:
    //    ages 0, 1, 8, 15 respectively
    //  - monthly, Jun and May (the only months present in the last
    //    six): ages 0 and 15
    // Union kept = {0,1,2,3,4,5,6,8,15}; everything else deletes.
    std::set<std::string> expected_delete;
    for (int age = 0; age < 30; ++age) {
        if (age <= 6 || age == 8 || age == 15) continue;
        expected_delete.insert(std::format("age-{:02}", age));
    }
    EXPECT_EQ(as_set(deleted), expected_delete);
}

TEST(Retention, MultipleSnapshotsInOneDayKeepsOnlyNewestForDaily) {
    const auto now = utc(2026, 6, 15, 12);
    std::vector<tv::SnapshotSummary> snaps{
        {"yesterday", utc(2026, 6, 14)},
        {"today-early", utc(2026, 6, 15, 1)},
        {"today-mid", utc(2026, 6, 15, 9)},
        {"today-late", utc(2026, 6, 15, 11)},
    };

    auto deleted = tv::select_snapshots_to_delete(snaps, policy(1, 0, 0), now);

    EXPECT_EQ(as_set(deleted),
              (std::set<std::string>{"yesterday", "today-early", "today-mid"}));
}

TEST(Retention, KeepAllDeletesNothing) {
    tv::RetentionPolicy p = policy(0, 0, 0);
    p.keep_all = true;
    std::vector<tv::SnapshotSummary> snaps{
        {"old", utc(2020, 1, 1)},
        {"new", utc(2026, 6, 15)},
    };

    EXPECT_TRUE(tv::select_snapshots_to_delete(snaps, p, utc(2026, 6, 15, 12)).empty());
}

TEST(Retention, EmptyInputDeletesNothing) {
    EXPECT_TRUE(tv::select_snapshots_to_delete({}, policy(7, 4, 6),
                                               utc(2026, 6, 15, 12))
                    .empty());
}

TEST(Retention, BoundaryTimestampsBelongToTheBucketTheyFallIn) {
    const auto now = utc(2026, 6, 15, 12);
    std::vector<tv::SnapshotSummary> snaps{
        {"newest", utc(2026, 6, 15)},
        {"week-boundary", utc(2026, 6, 8, 0, 0, 0)},       // Monday 00:00
        {"before-week", utc(2026, 6, 7, 23, 59, 59)},      // prior ISO week
        {"month-boundary", utc(2026, 5, 1, 0, 0, 0)},      // May 1 00:00
        {"before-month", utc(2026, 4, 30, 23, 59, 59)},    // April
    };

    auto deleted = tv::select_snapshots_to_delete(snaps, policy(0, 2, 2), now);

    EXPECT_EQ(as_set(deleted),
              (std::set<std::string>{"before-week", "before-month"}));
}

TEST(Retention, AliasesAreNotRead) {
    tv::RetentionPolicy p = policy(0, 0, 0);
    p.daily = 99;
    p.weekly = 99;
    p.monthly = 99;

    std::vector<tv::SnapshotSummary> snaps{
        {"old", utc(2026, 6, 1)},
        {"newest", utc(2026, 6, 15)},
    };

    auto deleted = tv::select_snapshots_to_delete(snaps, p, utc(2026, 6, 15, 12));

    // Only the newest-overall rule applies; the alias values must
    // not widen retention.
    EXPECT_EQ(as_set(deleted), (std::set<std::string>{"old"}));
}

TEST(Retention, CliStylePolicyHonouredWithoutJsonRoundTrip) {
    // Regression for the missed writer QA found post-F-14a:
    // cmd_backup_prune builds its policy by default-constructing
    // and assigning the three retention fields from the user's
    // --keep-* arguments, with NO JSON round-trip in the path.
    // A policy built that way must produce the requested
    // retention through the selection — under the trap, the
    // assigned values were ignored and the {7,4,6} defaults
    // silently applied to a destructive operation.
    std::vector<tv::SnapshotSummary> snaps;
    for (int age = 0; age < 20; ++age) {
        snaps.push_back({"s" + std::to_string(age),
                         utc(2026, 6, 15, 12) - days{age}});
    }
    auto now = utc(2026, 6, 15, 12);

    // The CLI's construction, with wide retention requested:
    // keep_daily assigned post-construction, tiers zeroed.
    tv::RetentionPolicy wide;
    wide.keep_daily = 30;
    wide.keep_weekly = 0;
    wide.keep_monthly = 0;
    EXPECT_TRUE(tv::select_snapshots_to_delete(snaps, wide, now).empty());

    // And narrow: only the last two days survive.
    tv::RetentionPolicy narrow;
    narrow.keep_daily = 2;
    narrow.keep_weekly = 0;
    narrow.keep_monthly = 0;
    auto deleted = tv::select_snapshots_to_delete(snaps, narrow, now);
    EXPECT_EQ(deleted.size(), 18u);
    EXPECT_EQ(as_set(deleted).count("s0"), 0u);
    EXPECT_EQ(as_set(deleted).count("s1"), 0u);
}

} // namespace

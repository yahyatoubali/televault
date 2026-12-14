#pragma once

#include "models/snapshot.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace tv {

// The minimum snapshot data the retention decision needs. Keeping
// this separate from Snapshot lets the GFS selection be tested as a
// pure function without constructing backup-engine state.
struct SnapshotSummary {
    std::string id;
    std::chrono::system_clock::time_point created_at;
};

// Select the snapshots that a grandfather-father-son (GFS) prune may
// delete.
//
// Retention is calculated in UTC. Snapshot timestamps are stored as
// epoch-based values, so local-time bucketing would make the result
// depend on where the binary happens to run. The keep set is:
//
//   * the newest snapshot overall, always;
//   * the newest snapshot in each of the last keep_daily UTC
//     calendar days;
//   * the newest snapshot in each of the last keep_weekly ISO weeks
//     (each week starts on Monday, UTC); and
//   * the newest snapshot in each of the last keep_monthly UTC
//     calendar months.
//
// Only RetentionPolicy::keep_* fields are read. The daily, weekly
// and monthly members are JSON compatibility aliases, never inputs
// to this decision. Delete candidates are returned in input order.
[[nodiscard]] inline std::vector<std::string> select_snapshots_to_delete(
    const std::vector<SnapshotSummary>& snaps,
    const RetentionPolicy& policy,
    std::chrono::system_clock::time_point now) {
    if (policy.keep_all || snaps.empty()) return {};

    using namespace std::chrono;

    auto day_number = [](system_clock::time_point tp) -> int64_t {
        return floor<days>(tp).time_since_epoch().count();
    };
    auto monday_number = [&day_number](system_clock::time_point tp) -> int64_t {
        const auto day = floor<days>(tp);
        const auto offset = (weekday{day}.c_encoding() + 6) % 7;
        return day_number(tp) - static_cast<int64_t>(offset);
    };
    auto month_number = [](system_clock::time_point tp) -> int64_t {
        const year_month_day ymd{floor<days>(tp)};
        return static_cast<int64_t>(static_cast<int>(ymd.year())) * 12 +
               static_cast<int64_t>(static_cast<unsigned>(ymd.month())) - 1;
    };
    auto is_newer = [&snaps](size_t candidate, size_t current) {
        if (snaps[candidate].created_at != snaps[current].created_at) {
            return snaps[candidate].created_at > snaps[current].created_at;
        }
        return snaps[candidate].id > snaps[current].id;
    };

    std::vector<bool> keep(snaps.size(), false);

    size_t newest = 0;
    for (size_t i = 1; i < snaps.size(); ++i) {
        if (is_newer(i, newest)) newest = i;
    }
    keep[newest] = true;

    const auto today = day_number(now);
    const auto current_monday = monday_number(now);
    const auto current_month = month_number(now);

    std::map<int64_t, size_t> newest_by_bucket;
    auto consider_bucket = [&](int64_t bucket, size_t i) {
        auto [it, inserted] = newest_by_bucket.emplace(bucket, i);
        if (!inserted && is_newer(i, it->second)) it->second = i;
    };

    if (policy.keep_daily > 0) {
        newest_by_bucket.clear();
        const int64_t first_day = today - static_cast<int64_t>(policy.keep_daily) + 1;
        for (size_t i = 0; i < snaps.size(); ++i) {
            const auto day = day_number(snaps[i].created_at);
            if (day >= first_day && day <= today) consider_bucket(day, i);
        }
        for (const auto& [bucket, i] : newest_by_bucket) keep[i] = true;
    }

    if (policy.keep_weekly > 0) {
        newest_by_bucket.clear();
        const int64_t first_monday =
            current_monday - static_cast<int64_t>(policy.keep_weekly - 1) * 7;
        for (size_t i = 0; i < snaps.size(); ++i) {
            const auto monday = monday_number(snaps[i].created_at);
            if (monday >= first_monday && monday <= current_monday) {
                consider_bucket(monday, i);
            }
        }
        for (const auto& [bucket, i] : newest_by_bucket) keep[i] = true;
    }

    if (policy.keep_monthly > 0) {
        newest_by_bucket.clear();
        const int64_t first_month = current_month - static_cast<int64_t>(policy.keep_monthly) + 1;
        for (size_t i = 0; i < snaps.size(); ++i) {
            const auto month = month_number(snaps[i].created_at);
            if (month >= first_month && month <= current_month) consider_bucket(month, i);
        }
        for (const auto& [bucket, i] : newest_by_bucket) keep[i] = true;
    }

    std::vector<std::string> to_delete;
    for (size_t i = 0; i < snaps.size(); ++i) {
        if (!keep[i]) to_delete.push_back(snaps[i].id);
    }
    return to_delete;
}

} // namespace tv

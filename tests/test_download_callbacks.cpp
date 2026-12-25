// F-19b — per-download progress callback isolation.
//
// Characterisation (recorded before the fix): TelegramClient's
// Impl held ONE shared file_progress_cb_ member, assigned by
// every download_file call and invoked by the update handler
// for ANY file's updateFile — so with two downloads in flight,
// the last-assigned callback received both files' progress and
// the first caller's callback never fired. This test drives a
// real TelegramClient over the F-13(e) ScriptedTdBoundary with
// two concurrent downloads and interleaved updateFile pushes;
// on the pre-fix code it FAILS (cross-talk), which is the
// characterisation evidence. Post-fix each callback must fire
// only with its own file_id, and both downloads complete.

#include <gtest/gtest.h>

#include "../src/telegram/client.hpp"
#include "scripted_td_boundary.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <vector>

namespace tda = td::td_api;
using tv::test::ScriptedTdBoundary;

namespace {

tda::object_ptr<tda::file> make_file(int32_t id, int64_t downloaded, bool completed) {
    auto f = tda::make_object<tda::file>();
    f->id_ = id;
    f->size_ = 1000;
    f->expected_size_ = 1000;
    auto local = tda::make_object<tda::localFile>();
    local->path_ = "";
    local->can_be_downloaded_ = true;
    local->is_downloading_active_ = !completed;
    local->is_downloading_completed_ = completed;
    local->downloaded_size_ = downloaded;
    f->local_ = std::move(local);
    auto remote = tda::make_object<tda::remoteFile>();
    remote->id_ = "remote-" + std::to_string(id);
    remote->unique_id_ = "uniq-" + std::to_string(id);
    f->remote_ = std::move(remote);
    return f;
}

struct CallbackRecorder {
    std::mutex m;
    std::vector<int32_t> seen;
    tv::FileProgressCallback callback() {
        return [this](int32_t file_id, int64_t, int64_t) {
            std::lock_guard lock(m);
            seen.push_back(file_id);
        };
    }
    bool only_saw(int32_t id) {
        std::lock_guard lock(m);
        return !seen.empty() &&
               std::all_of(seen.begin(), seen.end(),
                           [id](int32_t x) { return x == id; });
    }
};

struct DlFixture {
    std::filesystem::path root;
    ScriptedTdBoundary* boundary = nullptr;
    std::unique_ptr<tv::TelegramClient> client;

    explicit DlFixture(const char* tag) {
        namespace fs = std::filesystem;
        root = fs::temp_directory_path() /
               ("tv_f19b_" + std::string(tag) + "_" + std::to_string(::getpid()));
        fs::remove_all(root);
        fs::create_directories(root);
        ::setenv("XDG_CONFIG_HOME", root.c_str(), 1);
        ::setenv("XDG_DATA_HOME", root.c_str(), 1);

        auto scripted = std::make_unique<ScriptedTdBoundary>();
        boundary = scripted.get();

        boundary->on(tda::setTdlibParameters::ID,
                     [this](std::uint64_t qid) -> std::optional<::td::Client::Response> {
                         auto upd = tda::make_object<tda::updateAuthorizationState>();
                         upd->authorization_state_ =
                             tda::make_object<tda::authorizationStateWaitEncryptionKey>();
                         boundary->push_update(std::move(upd));
                         return ::td::Client::Response{qid, tda::make_object<tda::ok>()};
                     });
        boundary->on(tda::checkDatabaseEncryptionKey::ID,
                     [this](std::uint64_t qid) -> std::optional<::td::Client::Response> {
                         auto upd = tda::make_object<tda::updateAuthorizationState>();
                         upd->authorization_state_ =
                             tda::make_object<tda::authorizationStateReady>();
                         boundary->push_update(std::move(upd));
                         return ::td::Client::Response{qid, tda::make_object<tda::ok>()};
                     });
        // getFile / downloadFile: a generic in-progress file.
        // download_file only checks local completion state on
        // these responses; the per-file routing under test is
        // driven by the updateFile pushes, which carry real ids.
        auto generic_file = [](std::uint64_t qid) -> std::optional<::td::Client::Response> {
            return ::td::Client::Response{qid, make_file(0, 0, false)};
        };
        boundary->on(tda::getFile::ID, generic_file);
        boundary->on(tda::downloadFile::ID, generic_file);

        client = std::make_unique<tv::TelegramClient>(std::move(scripted));
    }

    ~DlFixture() {
        client.reset();
        std::filesystem::remove_all(root);
    }

    void authorize() {
        ASSERT_TRUE(client->connect());
        bool ok = false;
        for (int i = 0; i < 50 && !ok; ++i) {
            ok = client->is_authorized();
            if (!ok) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        ASSERT_TRUE(ok) << "scripted auth did not reach Ready";
    }

    void push_file_update(int32_t id, int64_t downloaded, bool completed) {
        auto upd = tda::make_object<tda::updateFile>();
        upd->file_ = make_file(id, downloaded, completed);
        boundary->push_update(std::move(upd));
    }

    int download_query_count() {
        auto log = boundary->sent_log();
        return static_cast<int>(std::count(log.begin(), log.end(), tda::downloadFile::ID));
    }
};

TEST(DownloadCallbacks, ConcurrentDownloadsAreIsolated) {
    DlFixture fx("iso");
    fx.authorize();

    CallbackRecorder rec_a, rec_b;
    bool result_a = false, result_b = false;
    std::thread ta([&] { result_a = fx.client->download_file(101, rec_a.callback()); });
    std::thread tb([&] { result_b = fx.client->download_file(202, rec_b.callback()); });

    // Wait until both downloadFile queries are on the boundary.
    bool both = false;
    for (int i = 0; i < 50 && !both; ++i) {
        both = fx.download_query_count() >= 2;
        if (!both) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    ASSERT_TRUE(both) << "both downloads should be in flight";

    // Interleaved progress, then completions.
    fx.push_file_update(101, 500, false);
    fx.push_file_update(202, 500, false);
    fx.push_file_update(202, 750, false);
    fx.push_file_update(101, 1000, true);
    fx.push_file_update(202, 1000, true);

    ta.join();
    tb.join();

    EXPECT_TRUE(result_a);
    EXPECT_TRUE(result_b);
    EXPECT_TRUE(rec_a.only_saw(101))
        << "callback A must fire, and only with file 101";
    EXPECT_TRUE(rec_b.only_saw(202))
        << "callback B must fire, and only with file 202";
}

// Soak shape (spec test vi): repeated downloads of the same file
// keep completing — behaviour-level evidence that no pending
// entry leaks (a leaked entry with a spent promise would break
// or hang a later download of the same file).
TEST(DownloadCallbacks, RepeatedDownloadsCompleteCleanly) {
    DlFixture fx("soak");
    fx.authorize();

    for (int round = 0; round < 3; ++round) {
        CallbackRecorder rec;
        bool result = false;
        std::thread t([&] { result = fx.client->download_file(303, rec.callback()); });
        bool sent = false;
        for (int i = 0; i < 50 && !sent; ++i) {
            sent = fx.download_query_count() >= round + 1;
            if (!sent) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        ASSERT_TRUE(sent);
        fx.push_file_update(303, 1000, true);
        t.join();
        EXPECT_TRUE(result) << "round " << round;
        EXPECT_TRUE(rec.only_saw(303)) << "round " << round;
    }
}

} // namespace

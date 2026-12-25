// F-23 — sync-wait cancellation + stall heartbeat.
//
// Drives a real TelegramClient over the F-13(e) spike's
// ScriptedTdBoundary (auth emulated exactly as in the spike:
// setTdlibParameters / checkDatabaseEncryptionKey answered, auth
// states pushed as updates) and exercises the four waits F-23
// made cancellable:
//
//   (i)   B1 send_query_sync abort — sendMessage dropped; the
//         shutdown flag releases send_text promptly.
//   (ii)  B2 wait_for_send abort — sendMessage accepted with a
//         pending sending state, success update never arrives;
//         the flag releases the 600 s wait promptly.
//   (iii) Heartbeat — dropped query, no flag: a waiting line
//         naming the operation appears at >= 5 s.
//   (iv)  Pre-set flag — send_query_sync refuses to start new
//         work (nothing is sent; the call returns immediately).
//   (v)   FLOOD_WAIT abort — scripted FLOOD_WAIT_30 backoff is
//         interrupted by the flag; the operation aborts instead
//         of retrying (exactly one sendMessage on the boundary).
//
// All cases run in seconds: the sliced waits are what make the
// behaviour testable without real 120 s / 600 s timeouts.

#include <gtest/gtest.h>

#include "../src/telegram/client.hpp"
#include "../src/util/shutdown.hpp"
#include "scripted_td_boundary.hpp"

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace tda = td::td_api;
using tv::test::ScriptedTdBoundary;

namespace {

constexpr int64_t CHAT = -1001234567890LL;

struct CancelFixture {
    std::filesystem::path root;
    ScriptedTdBoundary* boundary = nullptr;  // owned by the client once moved
    std::unique_ptr<tv::TelegramClient> client;

    explicit CancelFixture(const char* tag) {
        namespace fs = std::filesystem;
        root = fs::temp_directory_path() /
               ("tv_f23_" + std::string(tag) + "_" + std::to_string(::getpid()));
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

        client = std::make_unique<tv::TelegramClient>(std::move(scripted));
    }

    ~CancelFixture() {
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

    void drop_send_message() {
        boundary->on(tda::sendMessage::ID,
                     [](std::uint64_t) -> std::optional<::td::Client::Response> {
                         return std::nullopt;  // dead query
                     });
    }

    int send_count() {
        auto log = boundary->sent_log();
        return static_cast<int>(std::count(log.begin(), log.end(), tda::sendMessage::ID));
    }
};

// The promptness bound for every case in this suite is
// kPromptAbort (10 s), and the property it protects is the
// same in each: when the shutdown flag sets, a blocked send
// ABORTS — it does not wait out the thing it is blocked on.
// The counterfactuals are one to two orders of magnitude
// above the bound: the client's query deadline is 120 s
// (client.cpp's send_query_sync), a dropped query otherwise
// hangs indefinitely, and the FLOOD_WAIT case's backoff is
// 30 s. The mechanism's design latency is one 250 ms poll
// cycle of the wait loop; the worst abort latency observed
// under CI-class load was 2.125 s (Dec 2026 diagnosis), so
// 10 s carries ~5x headroom over evidence while standing
// 12x below the 120 s counterfactual (3x below the 30 s
// backoff). The previous 2 s bound was ~8 poll cycles and
// tripped on scheduling delay alone, testing the runner's
// load rather than the abort.
constexpr std::chrono::seconds kPromptAbort{10};

struct SendRun {
    std::atomic<bool> finished{false};
    std::atomic<int64_t> result{-1};
    std::thread worker;
    void start(tv::TelegramClient* client) {
        worker = std::thread([this, client] {
            result = client->send_text(CHAT, "f23 payload", 0);
            finished = true;
        });
    }
    // Set the flag, then require completion within `bound`.
    void release_and_join(std::chrono::seconds bound) {
        auto t0 = std::chrono::steady_clock::now();
        tv::g_shutdown.store(true);
        worker.join();
        auto dt = std::chrono::steady_clock::now() - t0;
        EXPECT_TRUE(finished.load());
        EXPECT_LT(dt, bound) << "wait did not abort promptly after the flag";
    }
};

class Cancellation : public ::testing::Test {
protected:
    void SetUp() override { tv::g_shutdown.store(false); }
    void TearDown() override { tv::g_shutdown.store(false); }
};

}  // namespace

// (i) B1: dropped send query; flag aborts send_query_sync.
TEST_F(Cancellation, DroppedQueryAbortsOnShutdown) {
    CancelFixture fx("b1");
    fx.drop_send_message();
    fx.authorize();

    SendRun run;
    run.start(fx.client.get());
    std::this_thread::sleep_for(std::chrono::seconds(1));
    ASSERT_FALSE(run.finished.load()) << "dead query should block send_text in B1";
    run.release_and_join(kPromptAbort);
    EXPECT_EQ(run.result.load(), 0);
}

// (ii) B2: accepted send, success update withheld; flag aborts
// wait_for_send.
TEST_F(Cancellation, UnconfirmedSendAbortsOnShutdown) {
    CancelFixture fx("b2");
    fx.boundary->on(tda::sendMessage::ID,
                    [](std::uint64_t qid) -> std::optional<::td::Client::Response> {
                        auto msg = tda::make_object<tda::message>();
                        msg->id_ = 777;
                        msg->chat_id_ = CHAT;
                        msg->sending_state_ =
                            tda::make_object<tda::messageSendingStatePending>();
                        return ::td::Client::Response{qid, std::move(msg)};
                    });
    fx.authorize();

    SendRun run;
    run.start(fx.client.get());
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ASSERT_FALSE(run.finished.load()) << "unconfirmed send should block in B2";
    run.release_and_join(kPromptAbort);
}

// (iii) Heartbeat: dropped query, no flag — a waiting line naming
// the operation appears; then the flag releases the worker.
TEST_F(Cancellation, HeartbeatNamesOperationDuringStall) {
    std::ostringstream oss;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(oss);
    auto logger = std::make_shared<spdlog::logger>("f23-capture", sink);
    logger->set_level(spdlog::level::info);
    logger->set_pattern("%v");
    auto previous = spdlog::default_logger();
    spdlog::set_default_logger(logger);

    CancelFixture fx("hb");
    fx.drop_send_message();
    fx.authorize();

    SendRun run;
    run.start(fx.client.get());
    std::this_thread::sleep_for(std::chrono::seconds(12));
    EXPECT_FALSE(run.finished.load());
    run.release_and_join(kPromptAbort);

    spdlog::set_default_logger(previous);
    const std::string captured = oss.str();
    EXPECT_NE(captured.find("send_text: still waiting for Telegram"), std::string::npos)
        << "no heartbeat line naming the operation within 12 s; captured:\n" << captured;
}

// (iv) Pre-set flag: no new work starts.
TEST_F(Cancellation, PreSetFlagStartsNoWork) {
    CancelFixture fx("pre");
    fx.drop_send_message();
    fx.authorize();

    tv::g_shutdown.store(true);
    auto t0 = std::chrono::steady_clock::now();
    int64_t rc = fx.client->send_text(CHAT, "f23 payload", 0);
    auto dt = std::chrono::steady_clock::now() - t0;
    EXPECT_EQ(rc, 0);
    EXPECT_LT(dt, kPromptAbort);  // guards 'waited anyway'; the property is carried by rc/send_count below
    EXPECT_EQ(fx.send_count(), 0) << "a query was sent despite the pre-set flag";
}

// (v) FLOOD_WAIT: backoff interrupted; no retry.
TEST_F(Cancellation, FloodWaitBackoffAbortsOnShutdown) {
    CancelFixture fx("fw");
    fx.boundary->on(tda::sendMessage::ID,
                    [](std::uint64_t qid) -> std::optional<::td::Client::Response> {
                        auto err = tda::make_object<tda::error>();
                        err->code_ = 429;
                        err->message_ = "FLOOD_WAIT_30";
                        return ::td::Client::Response{qid, std::move(err)};
                    });
    fx.authorize();

    SendRun run;
    run.start(fx.client.get());
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ASSERT_FALSE(run.finished.load()) << "should be inside the FLOOD_WAIT backoff";
    run.release_and_join(kPromptAbort);  // 10 s < the 30 s backoff it must not sleep out
    EXPECT_EQ(run.result.load(), 0);
    EXPECT_EQ(fx.send_count(), 1) << "the operation retried after interruption";
}

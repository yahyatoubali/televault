// F-13(e) Seam B — SPIKE test (time-boxed).
//
// The one scenario the spike must drive end-to-end: N2 dead-query on
// send_text. The scripted boundary emulates just enough of TDLib's
// auth conversation to get a real TelegramClient to the authorized
// state, then DROPS the sendMessage query. Expected product
// behaviour, from the code read in the F-13(e) spec: send_text's
// send goes through send_query_sync, which waits up to 120 s for a
// response that never comes — it does NOT fall into wait_for_send
// (that 600 s wait starts only after an accepted send). The test
// observes the block for ~3 s, then answers the dropped query late
// with an error to release the caller deterministically.
//
// Auth-emulation depth (what the scripted side had to fabricate):
//   - td_api::ok responses            (setTdlibParameters,
//                                      checkDatabaseEncryptionKey)
//   - td_api::updateAuthorizationState carrying
//       authorizationStateWaitEncryptionKey, then
//       authorizationStateReady
// i.e. 3 fabricated object types, 4 objects, no phone/code/QR states.

#include <gtest/gtest.h>

#include "../src/telegram/client.hpp"
#include "scripted_td_boundary.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

namespace tda = td::td_api;
using tv::test::ScriptedTdBoundary;

namespace {

struct SpikeFixture {
    std::filesystem::path root;
    ScriptedTdBoundary* boundary = nullptr;  // owned by the client once moved
    std::unique_ptr<tv::TelegramClient> client;

    SpikeFixture() {
        namespace fs = std::filesystem;
        root = fs::temp_directory_path() /
               ("tv_spike_" + std::to_string(::getpid()));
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
        // N2: sendMessage is a dead query — dropped, answered late by
        // the test body.
        boundary->on(tda::sendMessage::ID,
                     [](std::uint64_t) -> std::optional<::td::Client::Response> {
                         return std::nullopt;
                     });

        client = std::make_unique<tv::TelegramClient>(std::move(scripted));
    }

    ~SpikeFixture() {
        client.reset();
        std::filesystem::remove_all(root);
    }
};

}  // namespace

TEST(TdBoundarySpike, N2DeadQueryOnSendText) {
    SpikeFixture fx;
    ASSERT_TRUE(fx.client->connect());

    // Drive the scripted auth conversation to Ready.
    bool authorized = false;
    for (int i = 0; i < 50 && !authorized; ++i) {
        authorized = fx.client->is_authorized();
        if (!authorized) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    ASSERT_TRUE(authorized) << "scripted auth did not reach Ready";

    // send_text on a worker thread: the dropped sendMessage must block
    // it inside send_query_sync.
    std::atomic<bool> finished{false};
    std::atomic<int64_t> result{-1};
    std::thread worker([&] {
        result = fx.client->send_text(-1001234567890LL, "spike payload", 0);
        finished = true;
    });

    std::this_thread::sleep_for(std::chrono::seconds(3));
    EXPECT_FALSE(finished.load())
        << "dead query did not block send_text (it should be waiting "
           "in send_query_sync, not failed fast)";

    // Release the caller with a late error response.
    auto err = tda::make_object<tda::error>();
    err->code_ = 400;
    err->message_ = "scripted late error (spike)";
    fx.boundary->respond_late(fx.boundary->query_id_for(tda::sendMessage::ID),
                              std::move(err));
    worker.join();
    EXPECT_TRUE(finished.load());
    EXPECT_EQ(result.load(), 0);  // send_text reports failure as 0

    // The boundary saw the whole conversation, in order.
    auto log = fx.boundary->sent_log();
    auto pos = [&](std::int32_t id) {
        auto it = std::find(log.begin(), log.end(), id);
        return it == log.end() ? -1 : static_cast<int>(it - log.begin());
    };
    EXPECT_GE(pos(tda::setTdlibParameters::ID), 0);
    EXPECT_GT(pos(tda::checkDatabaseEncryptionKey::ID),
              pos(tda::setTdlibParameters::ID));
    EXPECT_GT(pos(tda::sendMessage::ID),
              pos(tda::checkDatabaseEncryptionKey::ID));
}

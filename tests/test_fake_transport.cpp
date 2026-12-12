// fake_transport_contract — the FakeTransport must pass its own contract
// before any suite built on it means anything (F-13a regression spec (4)(ii)).
//
// Exercises the fake through ITelegramTransport exactly as the consumers do.

#include "fake_transport.hpp"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace fs = std::filesystem;
using tv::test::FakeTransport;

static constexpr int64_t CHAT = -1001234567890LL;

class FakeTransportContract : public ::testing::Test {
protected:
    fs::path dir;
    void SetUp() override {
        dir = fs::temp_directory_path() /
              ("tv_fake_contract_" + std::to_string(::getpid()));
        fs::create_directories(dir);
    }
    void TearDown() override { fs::remove_all(dir); }

    std::string write_source(const std::string& name, const std::string& content) {
        auto p = dir / name;
        std::ofstream(p, std::ios::binary) << content;
        return p.string();
    }
    static std::string read_all(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }
};

TEST_F(FakeTransportContract, SendTextAppearsInHistory) {
    FakeTransport fake(dir);
    int64_t id = fake.send_text(CHAT, "hello vault");
    ASSERT_GT(id, 0);
    auto msg = fake.get_message(CHAT, id);
    EXPECT_EQ(msg.text, "hello vault");
    auto hist = fake.get_chat_history(CHAT, 0, 10);
    ASSERT_EQ(hist.size(), 1u);
    EXPECT_EQ(hist[0].id, id);
}

TEST_F(FakeTransportContract, PinThenGetPinnedReturnsIt) {
    FakeTransport fake(dir);
    int64_t id = fake.send_text(CHAT, "index");
    ASSERT_TRUE(fake.pin_message(CHAT, id));
    EXPECT_EQ(fake.get_pinned_message_id(CHAT), id);
}

TEST_F(FakeTransportContract, SendFileThenDownloadRoundTripsBytes) {
    FakeTransport fake(dir);
    auto src = write_source("chunk.bin", "chunk-bytes-0123456789");
    auto sent = fake.send_file_with_id(CHAT, src, 0);
    ASSERT_GT(sent.message_id, 0);
    ASSERT_GT(sent.file_id, 0);
    ASSERT_TRUE(fake.download_file_by_message(CHAT, sent.message_id));
    auto msg = fake.get_message(CHAT, sent.message_id);
    ASSERT_FALSE(msg.file_local_path.empty());
    EXPECT_EQ(read_all(msg.file_local_path), "chunk-bytes-0123456789");
    auto info = fake.get_file_info(sent.file_id);
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->size, 22u);
}

TEST_F(FakeTransportContract, AsyncVariantsComplete) {
    FakeTransport fake(dir);
    auto src = write_source("a.bin", "async-bytes");
    auto fut = fake.send_file_with_id_async(CHAT, src, 0);
    auto sent = fut.get();
    ASSERT_GT(sent.message_id, 0);
    auto dfut = fake.download_file_by_message_async(CHAT, sent.message_id);
    EXPECT_TRUE(dfut.get());
}

TEST_F(FakeTransportContract, DeleteRemovesMessage) {
    FakeTransport fake(dir);
    int64_t id = fake.send_text(CHAT, "to be deleted");
    ASSERT_TRUE(fake.delete_messages(CHAT, {id}));
    EXPECT_TRUE(fake.get_message(CHAT, id).text.empty());
    EXPECT_TRUE(fake.get_chat_history(CHAT, 0, 10).empty());
}

TEST_F(FakeTransportContract, EditReplacesText) {
    FakeTransport fake(dir);
    int64_t id = fake.send_text(CHAT, "v1");
    ASSERT_TRUE(fake.edit_message(CHAT, id, "v2"));
    EXPECT_EQ(fake.get_message(CHAT, id).text, "v2");
    EXPECT_FALSE(fake.edit_message(CHAT, 424242, "nope"));
}

TEST_F(FakeTransportContract, HistoryHonoursFromAndLimitNewestFirst) {
    FakeTransport fake(dir);
    std::vector<int64_t> ids;
    for (int i = 0; i < 5; ++i) ids.push_back(fake.send_text(CHAT, "m" + std::to_string(i)));
    auto page1 = fake.get_chat_history(CHAT, 0, 2);
    ASSERT_EQ(page1.size(), 2u);
    EXPECT_EQ(page1[0].id, ids[4]);
    EXPECT_EQ(page1[1].id, ids[3]);
    // From the oldest id of page 1 (inclusive): that id heads the next page.
    auto page2 = fake.get_chat_history(CHAT, page1.back().id, 2);
    ASSERT_EQ(page2.size(), 2u);
    EXPECT_EQ(page2[0].id, ids[3]);
    EXPECT_EQ(page2[1].id, ids[2]);
}

TEST_F(FakeTransportContract, MissingMessageReturnsEmptyInfo) {
    FakeTransport fake(dir);
    auto msg = fake.get_message(CHAT, 987654);
    EXPECT_EQ(msg.id, 0);
    EXPECT_TRUE(msg.text.empty());
    EXPECT_FALSE(fake.get_file_info(31337).has_value());
}

TEST_F(FakeTransportContract, SendFailureReportsZeroId) {
    FakeTransport fake(dir);
    fake.fail_sends = true;
    EXPECT_EQ(fake.send_text(CHAT, "never lands"), 0);
    auto src = write_source("x.bin", "x");
    EXPECT_EQ(fake.send_file_with_id(CHAT, src, 0).message_id, 0);
}

TEST_F(FakeTransportContract, DownloadFaultHooksFailThenSucceedAndCountAttempts) {
    FakeTransport fake(dir);
    auto src = write_source("c.bin", "payload");
    auto sent = fake.send_file_with_id(CHAT, src, 0);
    ASSERT_GT(sent.message_id, 0);
    fake.fail_downloads_remaining[sent.message_id] = 2;
    EXPECT_FALSE(fake.download_file_by_message(CHAT, sent.message_id));
    EXPECT_FALSE(fake.download_file_by_message(CHAT, sent.message_id));
    EXPECT_TRUE(fake.download_file_by_message(CHAT, sent.message_id));
    EXPECT_EQ(fake.download_attempts[sent.message_id], 3);
}

TEST_F(FakeTransportContract, CorruptNextDownloadFlipsByteOnce) {
    FakeTransport fake(dir);
    auto src = write_source("d.bin", "integrity");
    auto sent = fake.send_file_with_id(CHAT, src, 0);
    ASSERT_GT(sent.message_id, 0);
    fake.corrupt_next_download[sent.message_id] = true;
    ASSERT_TRUE(fake.download_file_by_message(CHAT, sent.message_id));
    auto msg = fake.get_message(CHAT, sent.message_id);
    EXPECT_NE(read_all(msg.file_local_path), "integrity");
    // The hook fired once: a retry re-downloads the pristine stored bytes.
    ASSERT_TRUE(fake.download_file_by_message(CHAT, sent.message_id));
    EXPECT_EQ(read_all(msg.file_local_path), "integrity");
}

TEST_F(FakeTransportContract, CallLogRecordsOpsInOrder) {
    FakeTransport fake(dir);
    int64_t id = fake.send_text(CHAT, "logged");
    fake.pin_message(CHAT, id);
    fake.edit_message(CHAT, id, "logged v2");
    ASSERT_EQ(fake.calls.size(), 3u);
    EXPECT_EQ(fake.calls[0].op, "send_text");
    EXPECT_EQ(fake.calls[1].op, "pin_message");
    EXPECT_EQ(fake.calls[1].msg_id, id);
    EXPECT_EQ(fake.calls[2].op, "edit_message");
    EXPECT_EQ(fake.calls[2].text, "logged v2");
}

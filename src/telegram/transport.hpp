#pragma once

// ITelegramTransport — the transport seam (Stage 1, F-13a).
//
// Exactly one interface over the TelegramClient surface, with TelegramClient
// as its production implementation. Consumers that only move messages/files
// (IndexManager, BackupEngine::Impl, TeleVault) depend on this interface, so
// tests can substitute a fake transport. Session concerns (connect, login,
// logout, api params, whoami) are NOT part of the interface — AuthFlow and
// SessionManager keep holding the concrete TelegramClient.
//
// Every method below has a traced caller in index.cpp, engine.cpp or
// vault.cpp; the set is not speculative. The shared value types
// (MessageInfo, FileInfo, FileProgressCallback, FileSendResult) live here so
// the interface header is self-contained; they were moved verbatim from
// client.hpp, and TelegramClient keeps a FileSendResult alias for source
// compatibility.

#include <cstdint>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <vector>

namespace tv {

struct MessageInfo {
    int64_t id{};
    std::string text;
    int64_t reply_to_msg_id{};
    int32_t file_id{}; // tdlib file ID if message has a document
    std::string file_local_path; // local path if downloaded
};

struct FileInfo {
    int32_t file_id{};
    uint64_t size{};
    uint64_t downloaded_size{};
    std::string local_path;
};

using FileProgressCallback = std::function<void(int32_t file_id, uint64_t downloaded, uint64_t total)>;

struct FileSendResult {
    int64_t message_id{};
    int32_t file_id{};
};

class ITelegramTransport {
public:
    virtual ~ITelegramTransport() = default;

    // Channel operations
    virtual bool set_channel(int64_t channel_id) = 0;

    // Message operations
    virtual int64_t send_text(int64_t chat_id, const std::string& text, int64_t reply_to = 0) = 0;
    virtual bool edit_message(int64_t chat_id, int64_t msg_id, const std::string& text) = 0;
    virtual bool delete_messages(int64_t chat_id, const std::vector<int64_t>& msg_ids) = 0;
    virtual MessageInfo get_message(int64_t chat_id, int64_t msg_id) const = 0;
    virtual std::vector<MessageInfo> get_chat_history(int64_t chat_id, int64_t from_msg_id = 0,
                                                      int limit = 100) const = 0;
    virtual int64_t get_pinned_message_id(int64_t chat_id) const = 0;
    virtual bool pin_message(int64_t chat_id, int64_t msg_id) = 0;

    // File operations
    virtual bool download_file_by_message(int64_t chat_id, int64_t msg_id, FileProgressCallback cb = {}) const = 0;
    virtual std::future<bool> download_file_by_message_async(int64_t chat_id, int64_t msg_id, FileProgressCallback cb = {}) const = 0;
    virtual std::optional<FileInfo> get_file_info(int32_t file_id) const = 0;
    virtual FileSendResult send_file_with_id(int64_t chat_id, const std::string& file_path, int64_t reply_to = 0) = 0;
    virtual std::future<FileSendResult> send_file_with_id_async(int64_t chat_id, const std::string& file_path, int64_t reply_to = 0) = 0;
};

} // namespace tv

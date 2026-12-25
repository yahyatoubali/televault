#pragma once

#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <optional>
#include <cstdint>
#include <span>
#include <mutex>
#include <atomic>
#include <future>

#include "transport.hpp"

namespace tv {

// MessageInfo, FileInfo, FileProgressCallback and FileSendResult are defined
// in transport.hpp (the F-13a seam header) so the interface is self-contained.

using AuthCodeCallback = std::function<std::string()>;
using AuthPasswordCallback = std::function<std::string()>;

// F-13(e) Seam B: the TDLib query boundary (defined in td_boundary.hpp,
// which is TDLib-heavy and included only where TDLib is linked).
class TdBoundary;

class TelegramClient : public ITelegramTransport {
public:
    TelegramClient();
    // Seam B injection: run this client over a scripted boundary
    // instead of a real td::Client (fault-injection tests).
    explicit TelegramClient(std::unique_ptr<TdBoundary> boundary);
    ~TelegramClient() override;

    TelegramClient(const TelegramClient&) = delete;
    TelegramClient& operator=(const TelegramClient&) = delete;

    // Connection & auth
    bool connect();
    bool is_authorized() const;
    bool login(AuthCodeCallback code_cb, AuthPasswordCallback pw_cb);
    // QR-code login (no phone number / SMS round-trip).
    bool login_qr(AuthPasswordCallback pw_cb);
    void logout();
    int32_t api_id() const;
    std::string api_hash() const;

    // Channel operations
    bool create_channel(const std::string& title);
    bool set_channel(int64_t channel_id) override;
    bool is_valid_channel(int64_t channel_id) const;
    // F-10: the failed §4 check ("C-2: ...") from the last
    // is_valid_channel call, or "" when it passed.
    std::string last_channel_check_error() const;
    int64_t get_channel_id() const;

    // Message operations
    int64_t send_text(int64_t chat_id, const std::string& text, int64_t reply_to = 0) override;
    int64_t send_file(int64_t chat_id, const std::string& file_path, int64_t reply_to = 0);
    bool edit_message(int64_t chat_id, int64_t msg_id, const std::string& text) override;
    bool delete_messages(int64_t chat_id, const std::vector<int64_t>& msg_ids) override;
    MessageInfo get_message(int64_t chat_id, int64_t msg_id) const override;
    std::vector<MessageInfo> get_chat_history(int64_t chat_id, int64_t from_msg_id = 0,
                                               int limit = 100) const override;
    int64_t get_pinned_message_id(int64_t chat_id) const override;
    bool pin_message(int64_t chat_id, int64_t msg_id) override;

    // File operations
    bool download_file(int32_t file_id, FileProgressCallback cb = {}) const;
    bool download_file_by_message(int64_t chat_id, int64_t msg_id, FileProgressCallback cb = {}) const override;
    std::future<bool> download_file_by_message_async(int64_t chat_id, int64_t msg_id, FileProgressCallback cb = {}) const override;
    std::optional<FileInfo> get_file_info(int32_t file_id) const override;
    // FileSendResult lives in transport.hpp; this alias keeps the historical
    // TelegramClient::FileSendResult spelling valid for existing callers.
    using FileSendResult = ::tv::FileSendResult;
    FileSendResult send_file_with_id(int64_t chat_id, const std::string& file_path, int64_t reply_to = 0) override;
    std::future<FileSendResult> send_file_with_id_async(int64_t chat_id, const std::string& file_path, int64_t reply_to = 0) override;

    // Whoami
    std::string get_my_username() const;
    int64_t get_my_id() const;

    // Tdlib parameters
    void set_api_params(int32_t api_id, const std::string& api_hash);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace tv

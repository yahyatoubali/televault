#pragma once

// FakeTransport — in-memory ITelegramTransport for tests (Stage 1, F-13a;
// design per QA test-plan §5.2, extended with the fault hooks F-12/F-19 need).
//
// Models one channel as a message map. send_file_with_id materialises the
// file's bytes to a real file under a temp dir, so the vault's local-path
// reads work unmodified. Every interface call is appended to an ordered call
// log the suites assert against. Fixture seeding (seed_*) bypasses the log —
// setup is not a call.
//
// Semantics copied from TelegramClient where tests depend on them:
//   - send failure is reported as message_id 0;
//   - get_message on a missing id returns a default MessageInfo (empty text);
//   - get_chat_history returns newest-first, honouring (from, limit), with
//     `from` inclusive (TDLib getChatHistory semantics).

#include "../src/telegram/transport.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace tv::test {

class FakeTransport : public ITelegramTransport {
public:
    struct Msg {
        int64_t id = 0;
        std::string text;
        int64_t reply_to = 0;
        int32_t file_id = 0;
        std::string file_local_path;
        std::vector<uint8_t> bytes; // file content when file_id != 0
    };

    struct Call {
        std::string op;
        int64_t chat_id = 0;
        int64_t msg_id = 0;   // target message id where applicable, else 0
        size_t text_len = 0;
        std::string text;     // full text for send/edit calls (assertions/debugging)
    };

    std::map<int64_t, Msg> messages; // the "channel"
    int64_t pinned_id = 0;
    int64_t next_id = 1000;
    int32_t next_file_id = 5000;
    int64_t channel_id_ = 0;
    mutable std::vector<Call> calls;

    // ── Fault hooks (F-12/F-19) ─────────────────────────────────────────
    // Fail the next N downloads of a given message id (attempt still counted).
    mutable std::map<int64_t, int> fail_downloads_remaining;
    // Flip one byte of the materialised file on the next download of a msg.
    mutable std::map<int64_t, bool> corrupt_next_download;
    // Per-message download attempt counters.
    mutable std::map<int64_t, int> download_attempts;
    // When true, send_text/send_file_with_id report failure (id 0).
    bool fail_sends = false;

    explicit FakeTransport(std::filesystem::path file_dir = {})
        : file_dir_(std::move(file_dir)) {
        if (file_dir_.empty()) {
            file_dir_ = std::filesystem::temp_directory_path() / "televault_fake_transport";
        }
        std::error_code ec;
        std::filesystem::create_directories(file_dir_, ec);
    }

    // ── Fixture seeding (not logged — setup is not a call) ──────────────
    void seed_message(int64_t id, std::string text, int64_t reply_to = 0) {
        Msg m;
        m.id = id;
        m.text = std::move(text);
        m.reply_to = reply_to;
        messages[id] = std::move(m);
        if (id >= next_id) next_id = id + 1;
    }
    void seed_pinned(int64_t id) { pinned_id = id; }

    const Msg* find(int64_t id) const {
        auto it = messages.find(id);
        return it == messages.end() ? nullptr : &it->second;
    }
    void clear_log() const { calls.clear(); }

    // ── ITelegramTransport ──────────────────────────────────────────────
    bool set_channel(int64_t channel_id) override {
        log("set_channel", channel_id, 0, "");
        channel_id_ = channel_id;
        return true;
    }

    int64_t send_text(int64_t chat_id, const std::string& text, int64_t reply_to = 0) override {
        log("send_text", chat_id, 0, text);
        if (fail_sends) return 0;
        Msg m;
        m.id = next_id++;
        m.text = text;
        m.reply_to = reply_to;
        int64_t id = m.id;
        messages[id] = std::move(m);
        return id;
    }

    bool edit_message(int64_t chat_id, int64_t msg_id, const std::string& text) override {
        log("edit_message", chat_id, msg_id, text);
        auto it = messages.find(msg_id);
        if (it == messages.end()) return false;
        it->second.text = text;
        return true;
    }

    bool delete_messages(int64_t chat_id, const std::vector<int64_t>& msg_ids) override {
        for (int64_t id : msg_ids) log("delete_messages", chat_id, id, "");
        for (int64_t id : msg_ids) messages.erase(id);
        return true;
    }

    MessageInfo get_message(int64_t chat_id, int64_t msg_id) const override {
        log("get_message", chat_id, msg_id, "");
        auto it = messages.find(msg_id);
        if (it == messages.end()) return {};
        return to_info(it->second);
    }

    std::vector<MessageInfo> get_chat_history(int64_t chat_id, int64_t from_msg_id = 0,
                                              int limit = 100) const override {
        log("get_chat_history", chat_id, from_msg_id, "");
        std::vector<MessageInfo> out;
        // Newest-first; `from` inclusive (TDLib semantics); limit honoured.
        for (auto it = messages.rbegin(); it != messages.rend() && (int)out.size() < limit; ++it) {
            if (from_msg_id != 0 && it->first > from_msg_id) continue;
            out.push_back(to_info(it->second));
        }
        return out;
    }

    int64_t get_pinned_message_id(int64_t chat_id) const override {
        log("get_pinned_message_id", chat_id, 0, "");
        return pinned_id;
    }

    bool pin_message(int64_t chat_id, int64_t msg_id) override {
        log("pin_message", chat_id, msg_id, "");
        if (!messages.contains(msg_id)) return false;
        pinned_id = msg_id;
        return true;
    }

    FileSendResult send_file_with_id(int64_t chat_id, const std::string& file_path,
                                     int64_t reply_to = 0) override {
        log("send_file_with_id", chat_id, 0, file_path);
        if (fail_sends) return {};
        std::ifstream in(file_path, std::ios::binary);
        if (!in) return {};
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
        return store_file(chat_id, std::move(bytes), reply_to);
    }

    std::future<FileSendResult> send_file_with_id_async(int64_t chat_id, const std::string& file_path,
                                                        int64_t reply_to = 0) override {
        return std::async(std::launch::deferred, [this, chat_id, file_path, reply_to] {
            return send_file_with_id(chat_id, file_path, reply_to);
        });
    }

    bool download_file_by_message(int64_t chat_id, int64_t msg_id, FileProgressCallback cb = {}) const override {
        log("download_file_by_message", chat_id, msg_id, "");
        download_attempts[msg_id]++;
        auto it = messages.find(msg_id);
        if (it == messages.end() || it->second.file_id == 0) return false;
        auto fit = fail_downloads_remaining.find(msg_id);
        if (fit != fail_downloads_remaining.end() && fit->second > 0) {
            fit->second--;
            return false;
        }
        // A download (re)materialises the file from the stored bytes, like a
        // real TDLib download writing the local path; then the corrupt hook,
        // if armed, flips a byte in what landed (and disarms).
        write_file(it->second.file_local_path, it->second.bytes);
        auto cit = corrupt_next_download.find(msg_id);
        if (cit != corrupt_next_download.end() && cit->second) {
            cit->second = false;
            if (!it->second.bytes.empty()) {
                std::vector<uint8_t> bad = it->second.bytes;
                bad[0] ^= 0xFF;
                write_file(it->second.file_local_path, bad);
            }
        }
        if (cb) cb(it->second.file_id, it->second.bytes.size(), it->second.bytes.size());
        return true;
    }

    std::future<bool> download_file_by_message_async(int64_t chat_id, int64_t msg_id,
                                                     FileProgressCallback cb = {}) const override {
        return std::async(std::launch::deferred, [this, chat_id, msg_id, cb] {
            return download_file_by_message(chat_id, msg_id, cb);
        });
    }

    std::optional<FileInfo> get_file_info(int32_t file_id) const override {
        log("get_file_info", 0, 0, "");
        for (const auto& [id, m] : messages) {
            if (m.file_id == file_id) {
                FileInfo fi;
                fi.file_id = file_id;
                fi.size = m.bytes.size();
                fi.downloaded_size = m.bytes.size();
                fi.local_path = m.file_local_path;
                return fi;
            }
        }
        return std::nullopt;
    }

private:
    std::filesystem::path file_dir_;

    void log(const char* op, int64_t chat_id, int64_t msg_id, const std::string& text) const {
        calls.push_back(Call{op, chat_id, msg_id, text.size(), text});
    }

    static MessageInfo to_info(const Msg& m) {
        MessageInfo info;
        info.id = m.id;
        info.text = m.text;
        info.reply_to_msg_id = m.reply_to;
        info.file_id = m.file_id;
        info.file_local_path = m.file_local_path;
        return info;
    }

    void write_file(const std::string& path, const std::vector<uint8_t>& bytes) const {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
    }

    FileSendResult store_file(int64_t chat_id, std::vector<uint8_t> bytes, int64_t reply_to) {
        Msg m;
        m.id = next_id++;
        m.reply_to = reply_to;
        m.file_id = next_file_id++;
        m.bytes = bytes;
        m.file_local_path = (file_dir_ / ("f" + std::to_string(m.file_id))).string();
        write_file(m.file_local_path, m.bytes);
        FileSendResult r{m.id, m.file_id};
        messages[m.id] = std::move(m);
        (void)chat_id;
        return r;
    }
};

} // namespace tv::test

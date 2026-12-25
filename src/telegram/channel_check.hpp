#pragma once

// F-10: the channel-privacy decision, extracted as a pure function so
// it is unit-testable without TDLib (the client maps td_api objects
// into ChannelProperties; this header decides). The checks are the
// Security Auditor's §4 list, cited by id in every verdict:
//   C-1 the chat is a supergroup CHANNEL (not a group / private chat)
//   C-2 it has no public username (no discoverability)
//   C-4 the signed-in account is creator, or an administrator with
//       post + edit + delete + PIN rights (pin carries the index)
//   C-8 sole membership: member count is exactly 1 (anyone else in
//       the channel already reads all plaintext metadata)
// Scope honesty (C-7): a pass proves "private and mine at setup
// time" — nothing about Telegram-side confidentiality.

#include <cstdint>
#include <string>

namespace tv {

enum class ChatKind { PrivateChat, BasicGroup, Supergroup, SecretChat, Unknown };
enum class MemberStatus { Creator, Administrator, Member, Restricted, Left, Kicked, Unknown };

struct ChannelProperties {
    ChatKind kind{ChatKind::Unknown};
    bool is_channel{false};
    std::string username;              // active public username, "" = none
    MemberStatus status{MemberStatus::Unknown};
    bool can_post{false};
    bool can_edit{false};
    bool can_delete{false};
    bool can_pin{false};
    int32_t member_count{0};           // <= 0 = unknown
};

struct ChannelVerdict {
    bool ok{false};
    std::string check;                 // "C-1" / "C-2" / "C-4" / "C-8" when !ok
    std::string reason;                // human-readable, names the failed property
};

inline ChannelVerdict channel_properties_ok(const ChannelProperties& p) {
    if (p.kind != ChatKind::Supergroup || !p.is_channel) {
        return {false, "C-1", "chat is not a supergroup channel"};
    }
    if (!p.username.empty()) {
        return {false, "C-2", "channel has a public username (@" + p.username + ") — TeleVault requires a private channel"};
    }
    const bool rights_ok = p.status == MemberStatus::Creator ||
        (p.status == MemberStatus::Administrator && p.can_post && p.can_edit && p.can_delete && p.can_pin);
    if (!rights_ok) {
        return {false, "C-4", "you are not the channel's creator or an administrator with post/edit/delete/pin rights"};
    }
    if (p.member_count > 1) {
        return {false, "C-8", "channel has " + std::to_string(p.member_count) +
                              " members — TeleVault metadata is plaintext to every member; use a channel only you are in"};
    }
    if (p.member_count <= 0) {
        return {false, "C-8", "channel member count could not be verified"};
    }
    return {true, "", ""};
}

} // namespace tv

// F-10: the §4 channel-validation matrix against the pure helper in
// telegram/channel_check.hpp (no TDLib needed — the client maps
// td_api objects into ChannelProperties and this decides).
#include <gtest/gtest.h>

#include "telegram/channel_check.hpp"

using namespace tv;

namespace {
ChannelProperties compliant() {
    ChannelProperties p;
    p.kind = ChatKind::Supergroup;
    p.is_channel = true;
    p.username = "";
    p.status = MemberStatus::Creator;
    p.member_count = 1;
    return p;
}
} // namespace

TEST(ChannelValidation, PrivateChannelCreatorSoleMemberOk) {
    EXPECT_TRUE(channel_properties_ok(compliant()).ok);
}

TEST(ChannelValidation, AdminWithFullRightsOk) {
    auto p = compliant();
    p.status = MemberStatus::Administrator;
    p.can_post = p.can_edit = p.can_delete = p.can_pin = true;
    EXPECT_TRUE(channel_properties_ok(p).ok);
}

TEST(ChannelValidation, AdminMissingPinRightsFailsC4) {
    auto p = compliant();
    p.status = MemberStatus::Administrator;
    p.can_post = p.can_edit = p.can_delete = true;
    p.can_pin = false; // pin carries the VaultIndex — load-bearing
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-4");
}

TEST(ChannelValidation, PublicUsernameFailsC2) {
    auto p = compliant();
    p.username = "myvault";
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-2");
}

TEST(ChannelValidation, BasicGroupFailsC1) {
    auto p = compliant();
    p.kind = ChatKind::BasicGroup;
    p.is_channel = false;
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-1");
}

TEST(ChannelValidation, NonChannelSupergroupFailsC1) {
    auto p = compliant();
    p.is_channel = false;
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-1");
}

TEST(ChannelValidation, PlainMemberFailsC4) {
    auto p = compliant();
    p.status = MemberStatus::Member;
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-4");
}

// The Auditor's T-4 fifth case: a compliant channel with a second
// member fails C-8 — metadata is plaintext to every member.
TEST(ChannelValidation, SecondMemberFailsC8) {
    auto p = compliant();
    p.member_count = 2;
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-8");
}

TEST(ChannelValidation, UnverifiableMemberCountFailsC8) {
    auto p = compliant();
    p.member_count = 0; // full-info read gave nothing usable
    auto v = channel_properties_ok(p);
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.check, "C-8");
}

// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "util/RedeemAuto.hpp"

#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS

#    include "Test.hpp"
#    include "util/RedeemPin.hpp"

using namespace chatterino;
using namespace chatterino::satorino;

namespace {

const auto NOW = QDateTime::fromString("2026-12-26T12:00:00Z", Qt::ISODate);

GqlChannelPointReward reward()
{
    GqlChannelPointReward r;
    r.id = "a";
    r.pricingType = "POINTS";
    r.cost = 100;
    r.isEnabled = true;
    r.isInStock = true;
    return r;
}

AutoRedeemAction action(const GqlChannelPointReward &r, qint64 balance = 100)
{
    return decideAutoRedeem(r, balance, false, NOW).action;
}

}  // namespace

TEST(RedeemAuto, RedeemsWhenAvailableAndAffordable)
{
    EXPECT_EQ(action(reward()), AutoRedeemAction::Redeem);
    EXPECT_EQ(action(reward(), 99), AutoRedeemAction::Wait);
    EXPECT_EQ(action(reward(), -1), AutoRedeemAction::Wait);
    EXPECT_EQ(decideAutoRedeem(reward(), -1, true, NOW).action,
              AutoRedeemAction::Redeem);
}

TEST(RedeemAuto, WaitsForTheCooldownToEnd)
{
    auto r = reward();
    r.globalCooldownSeconds = 60;
    r.cooldownExpiresAt = NOW.addSecs(30);
    const auto waiting = decideAutoRedeem(r, 100, false, NOW);
    EXPECT_EQ(waiting.action, AutoRedeemAction::Wait);
    EXPECT_GE(waiting.waitMs, 30'000);
    EXPECT_LT(waiting.waitMs, 31'000);

    r.cooldownExpiresAt = NOW.addSecs(-1);
    EXPECT_EQ(action(r), AutoRedeemAction::Redeem);
    r.isInStock = false;
    const auto late = decideAutoRedeem(r, 100, false, NOW);
    EXPECT_EQ(late.action, AutoRedeemAction::Wait);
    EXPECT_GT(late.waitMs, 0);
}

TEST(RedeemAuto, WaitsWhileUnavailable)
{
    auto r = reward();
    r.isPaused = true;
    EXPECT_EQ(action(r), AutoRedeemAction::Wait);
    r = reward();
    r.isEnabled = false;
    EXPECT_EQ(action(r), AutoRedeemAction::Wait);
    r = reward();
    r.isInStock = false;
    EXPECT_EQ(action(r), AutoRedeemAction::Wait);
    r = reward();
    r.isCached = true;
    EXPECT_EQ(action(r), AutoRedeemAction::Wait);
}

TEST(RedeemAuto, StopsForUnsupportedRewards)
{
    auto r = reward();
    r.isUserInputRequired = true;
    EXPECT_EQ(action(r), AutoRedeemAction::Stop);
    r = reward();
    r.isAutomatic = true;
    EXPECT_EQ(action(r), AutoRedeemAction::Stop);
    r = reward();
    r.pricingType = "BITS";
    EXPECT_EQ(action(r), AutoRedeemAction::Stop);
}

TEST(RedeemAuto, OnlyRewardsWithoutACooldownAreRedeemedOnce)
{
    auto r = reward();
    EXPECT_TRUE(autoRedeemsOnce(r));
    r.globalCooldownSeconds = 1;
    EXPECT_FALSE(autoRedeemsOnce(r));
}

TEST(RedeemAuto, ErrorsWithoutAnAnswerFromTwitchAreUnconfirmed)
{
    EXPECT_TRUE(autoRedeemUnconfirmed("Network Error: timeout"));
    EXPECT_TRUE(autoRedeemUnconfirmed("Failed to parse GQL response"));
    EXPECT_FALSE(autoRedeemUnconfirmed("Twitch API Error: NOT_ENOUGH_POINTS"));
    EXPECT_TRUE(autoRedeemLimitReached("Twitch API Error: MAX_PER_STREAM"));
    EXPECT_FALSE(autoRedeemLimitReached("Twitch API Error: UNKNOWN"));
}

TEST(RedeemAuto, StarCanAlwaysBeTurnedOff)
{
    EXPECT_TRUE(autoRedeemButtonEnabled({.on = true, .channelReady = true}));
    EXPECT_FALSE(autoRedeemButtonEnabled({.on = true}));
    EXPECT_FALSE(autoRedeemButtonEnabled(
        {.channelReady = true, .supported = false, .fresh = true}));
    EXPECT_FALSE(autoRedeemButtonEnabled(
        {.channelReady = true, .supported = true, .fresh = false}));
    EXPECT_TRUE(autoRedeemButtonEnabled(
        {.channelReady = true, .supported = true, .fresh = true}));
}

#endif

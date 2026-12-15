// SPDX-License-Identifier: MIT

#include "util/SatorinoReload.hpp"

#include "Test.hpp"

using namespace chatterino::satorino;

TEST(SatorinoReload, OneResultAfterAllNestedWork)
{
    QStringList results;
    auto collect = [&](QString text) { results.append(text); };
    ReloadTicket slow;
    {
        ReloadScope outer(true, collect);
        slow = ReloadScope::track("A");
        ReloadScope inner(true, collect);
        ReloadScope::track("B")->succeed();
    }
    EXPECT_TRUE(results.isEmpty());
    slow->succeed();
    slow.reset();
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results.front(), "all emotes and badges have been reloaded");
}

TEST(SatorinoReload, CancelledOrFailedWorkNeverClaimsSuccess)
{
    QStringList results;
    {
        ReloadScope action(true, [&](QString text) { results.append(text); });
        ReloadScope::track("A")->succeed();
        ReloadScope::track("B");
        ReloadScope::track("B");
        ReloadScope::track("C");
    }
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results.front(), "Reload failed: B, C");
}

TEST(SatorinoReload, DisabledAutomaticAndNoOpAreSilent)
{
    EXPECT_FALSE(ReloadScope::track("A"));
    {
        ReloadScope action(false, [](QString) { ADD_FAILURE(); });
        EXPECT_FALSE(ReloadScope::active());
        EXPECT_FALSE(ReloadScope::track("A"));
    }
    ReloadScope empty(true, [](QString) { ADD_FAILURE(); });
}

TEST(SatorinoReload, FullAndPartialHotkeysSelectOriginalProviders)
{
    const auto full = reloadPlan({});
    EXPECT_TRUE(full.channel && full.subscriber && full.globalBadges);
    const auto channel = reloadPlan({"channel"});
    EXPECT_TRUE(channel.channel && !channel.subscriber && !channel.globalBadges);
    const auto subscriber = reloadPlan({"subscriber"});
    EXPECT_TRUE(!subscriber.channel && subscriber.subscriber &&
                !subscriber.globalBadges);
}

TEST(SatorinoReload, EmptyChannelIsSuccessButProviderFailureWins)
{
    QStringList results;
    auto collect = [&](QString text) { results.append(text); };
    {
        ReloadScope menu(true, collect);
        ReloadScope::track("7TV")->emoteError(404);
    }
    {
        ReloadScope hotkey(true, collect);
        ReloadScope::track("7TV")->emoteError(404);
        ReloadScope::track("BetterTTV")->emoteError(503);
    }
    ASSERT_EQ(results.size(), 2);
    EXPECT_EQ(results.front(), "all emotes and badges have been reloaded");
    EXPECT_EQ(results.back(), "Reload failed: BetterTTV");
}

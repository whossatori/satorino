// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/highlights/MentionTabData.hpp"
#include "Test.hpp"

using namespace chatterino::satorino;

namespace {

const QString MENTION = USER_MENTION_SOURCE.toString();

QVector<MentionTab> badgeTab()
{
    return {{.id = "one", .name = "Badges", .sources = {"badge"}}};
}

}  // namespace

TEST(MentionTabs, NothingChangesWithoutTabs)
{
    EXPECT_EQ(routeMention({"badge"}, true, {}, true),
              (MentionRoute{.mentions = true}));
    EXPECT_EQ(routeMention({"badge"}, false, {}, true), MentionRoute{});
}

TEST(MentionTabs, MatchingMessagesOnlyGoToTheirTabs)
{
    EXPECT_EQ(routeMention({"badge", "some-id"}, true, badgeTab(), false),
              (MentionRoute{.tabs = {"one"}}));
    // Tabs don't depend on the highlight's "show in mentions"
    EXPECT_EQ(routeMention({"badge"}, false, badgeTab(), true),
              (MentionRoute{.tabs = {"one"}}));

    auto tabs = badgeTab();
    tabs.push_back({.id = "two", .name = "Mods", .sources = {"some-id"}});
    EXPECT_EQ(routeMention({"badge", "some-id"}, true, tabs, true),
              (MentionRoute{.tabs = {"one", "two"}}));
}

TEST(MentionTabs, UserMentionsStayInMentionsUnlessATabWantsThem)
{
    const QStringList sources{"yourusername", MENTION, "badge"};
    EXPECT_EQ(routeMention(sources, true, badgeTab(), true),
              (MentionRoute{.mentions = true}));

    auto tabs = badgeTab();
    tabs.push_back({.id = "two", .name = "Me", .sources = {"yourusername"}});
    EXPECT_EQ(routeMention(sources, true, tabs, true),
              (MentionRoute{.tabs = {"two"}}));
}

TEST(MentionTabs, OtherHighlightsStayOutOfMentionsIfWanted)
{
    EXPECT_EQ(routeMention({"message"}, true, badgeTab(), true),
              MentionRoute{});
    EXPECT_EQ(routeMention({"message"}, true, badgeTab(), false),
              (MentionRoute{.mentions = true}));
}

TEST(MentionTabs, ChannelNamesRoundTrip)
{
    const auto id = mentionTabId();
    const auto name = mentionTabChannelName(id);
    EXPECT_EQ(name, name.toLower());
    EXPECT_EQ(mentionTabIdFromChannel(name), id);
    EXPECT_TRUE(mentionTabIdFromChannel("/mentions").isEmpty());
    EXPECT_TRUE(mentionTabIdFromChannel("/mentions-").isEmpty());
    EXPECT_TRUE(mentionTabIdFromChannel("/mentions-a/../b").isEmpty());
    EXPECT_TRUE(mentionTabIdFromChannel("forsen").isEmpty());
}

TEST(MentionTabs, SavingKeepsTabsAndDropsBrokenOnes)
{
    const auto tabs = badgeTab();
    EXPECT_EQ(parseMentionTabs(serializeMentionTabs(tabs)), tabs);
    EXPECT_TRUE(serializeMentionTabs({}).isEmpty());
    EXPECT_TRUE(parseMentionTabs("").isEmpty());
    EXPECT_TRUE(parseMentionTabs("{").isEmpty());
    EXPECT_EQ(parseMentionTabs(R"([
        {"id": "one", "name": "Badges", "sources": ["badge", "badge", ""]},
        {"id": "one", "name": "Duplicate"},
        {"id": "Not/Valid", "name": "x"},
        {"id": "two", "name": " "}
    ])"),
              tabs);
}

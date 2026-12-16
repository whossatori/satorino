// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "util/EmotePopupGroups.hpp"

#include "Test.hpp"

#include <QString>
#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <array>
#include <vector>

using namespace chatterino::satorino;
using namespace Qt::StringLiterals;

namespace {
const auto &LABELS = sevenTvPopupEmoteLabels();

struct Entry {
    int id;
    QString name;
    bool zeroWidth;
};

const std::vector<Entry> ENTRIES{
    {1, u"a-overlay"_s, true},
    {2, u"b-normal"_s, false},
    {3, u"c-overlay"_s, true},
    {4, u"d-normal"_s, false},
};

auto groupFor(const Entry &entry)
{
    return sevenTvPopupEmoteGroup(entry.zeroWidth);
}

bool all(const Entry &)
{
    return true;
}
}  // namespace

TEST(EmotePopupGroups, EmptyInputHasNoHeaders)
{
    EXPECT_TRUE(
        groupEmotePopup(std::vector<Entry>{}, LABELS, groupFor, all).empty());
}

TEST(EmotePopupGroups, StablePartitionConservesAllEntries)
{
    const auto groups = groupEmotePopup(ENTRIES, LABELS, groupFor, all);
    ASSERT_EQ(groups.size(), 2U);
    EXPECT_EQ(groups[0].title, LABELS[0]);
    EXPECT_EQ(groups[1].title, LABELS[1]);
    ASSERT_EQ(groups[0].emotes.size(), 2U);
    ASSERT_EQ(groups[1].emotes.size(), 2U);
    EXPECT_EQ(groups[0].emotes[0].id, 1);
    EXPECT_EQ(groups[0].emotes[1].id, 3);
    EXPECT_EQ(groups[1].emotes[0].id, 2);
    EXPECT_EQ(groups[1].emotes[1].id, 4);
    std::vector<int> ids;
    for (const auto &group : groups)
    {
        for (const auto &emote : group.emotes)
        {
            ids.push_back(emote.id);
        }
    }
    std::ranges::sort(ids);
    EXPECT_EQ(ids, (std::vector<int>{1, 2, 3, 4}));
}

TEST(EmotePopupGroups, EmptySubsectionsAreOmitted)
{
    for (const auto &entry : ENTRIES)
    {
        const auto groups =
            groupEmotePopup(std::vector<Entry>{entry}, LABELS, groupFor, all);
        ASSERT_EQ(groups.size(), 1U);
        EXPECT_EQ(groups.front().title,
                  LABELS[sevenTvPopupEmoteGroup(entry.zeroWidth)]);
        ASSERT_EQ(groups.front().emotes.size(), 1U);
        EXPECT_EQ(groups.front().emotes.front().id, entry.id);
    }
}

TEST(EmotePopupGroups, SearchKeepsGroupAndSurvivingEntryOrder)
{
    const auto groups =
        groupEmotePopup(ENTRIES, LABELS, groupFor, [](const Entry &entry) {
            return entry.name.contains(u"overlay", Qt::CaseInsensitive) ||
                   entry.id == 4;
        });
    ASSERT_EQ(groups.size(), 2U);
    EXPECT_EQ(groups[0].title, LABELS[0]);
    EXPECT_EQ(groups[1].title, LABELS[1]);
    ASSERT_EQ(groups[0].emotes.size(), 2U);
    EXPECT_EQ(groups[0].emotes[0].id, 1);
    EXPECT_EQ(groups[0].emotes[1].id, 3);
    ASSERT_EQ(groups[1].emotes.size(), 1U);
    EXPECT_EQ(groups[1].emotes.front().id, 4);
}

TEST(EmotePopupGroups, SearchHidesEmptySubsectionsAndAllEmptyResults)
{
    const auto overlayOnly =
        groupEmotePopup(ENTRIES, LABELS, groupFor, [](const Entry &entry) {
            return entry.name.contains(u"OVERLAY", Qt::CaseInsensitive);
        });
    ASSERT_EQ(overlayOnly.size(), 1U);
    EXPECT_EQ(overlayOnly.front().title, LABELS[0]);
    EXPECT_TRUE(groupEmotePopup(ENTRIES, LABELS, groupFor, [](const Entry &) {
                    return false;
                }).empty());
}

// satorino: API types, not emote IDs/names or arbitrary non-subscription fallback.
TEST(EmotePopupGroups, TwitchTypesUseOnlyDocumentedPositiveClassifications)
{
    EXPECT_EQ(twitchPopupEmoteCategory(u"globals"),
              TwitchPopupEmoteCategory::Default);
    EXPECT_EQ(twitchPopupEmoteCategory(u"smilies"),
              TwitchPopupEmoteCategory::Default);
    EXPECT_EQ(twitchPopupEmoteCategory(u"hypetrain"),
              TwitchPopupEmoteCategory::HypeTrain);
    const std::array<QString, 13> otherTypes{
        u""_s,           u"none"_s,          u"bitstier"_s,
        u"follower"_s,   u"subscriptions"_s, u"channelpoints"_s,
        u"rewards"_s,    u"prime"_s,         u"turbo"_s,
        u"owl2019"_s,    u"twofactor"_s,     u"limitedtime"_s,
        u"future-type"_s};
    for (const auto &type : otherTypes)
    {
        EXPECT_EQ(twitchPopupEmoteCategory(type),
                  TwitchPopupEmoteCategory::Other);
    }
}

TEST(EmotePopupGroups, TwitchPartitionConservesUnknownAndRestrictedTypes)
{
    // These are synthetic type strings, never IDs or guessed emote-name prefixes.
    const std::vector<QString> types{u"prime"_s,   u"hypetrain"_s, u"globals"_s,
                                     u"rewards"_s, u"smilies"_s,   u""_s};
    const auto groups = groupEmotePopup(
        types, twitchPopupEmoteLabels(),
        [](const QString &type) {
            return twitchPopupEmoteCategory(type);
        },
        [](const QString &) {
            return true;
        });
    ASSERT_EQ(groups.size(), 3U);
    EXPECT_EQ(groups[0].title, u"Default emotes"_s);
    EXPECT_EQ(groups[1].title, u"Hype Train emotes"_s);
    EXPECT_EQ(groups[2].title, u"Other emotes"_s);
    EXPECT_EQ(groups[0].emotes,
              (std::vector<QString>{u"globals"_s, u"smilies"_s}));
    EXPECT_EQ(groups[1].emotes, (std::vector<QString>{u"hypetrain"_s}));
    EXPECT_EQ(groups[2].emotes,
              (std::vector<QString>{u"prime"_s, u"rewards"_s, u""_s}));
    auto allTypes = groups[0].emotes;
    allTypes.insert(allTypes.end(), groups[1].emotes.begin(),
                    groups[1].emotes.end());
    allTypes.insert(allTypes.end(), groups[2].emotes.begin(),
                    groups[2].emotes.end());
    auto expected = types;
    std::ranges::sort(expected);
    std::ranges::sort(allTypes);
    EXPECT_EQ(allTypes, expected);
}

TEST(EmotePopupGroups, TwitchSearchHidesEmptyCategoriesWithoutRelabelling)
{
    const std::vector<QString> types{u"hypetrain"_s, u"globals"_s, u"prime"_s,
                                     u"smilies"_s};
    const auto groups = groupEmotePopup(
        types, twitchPopupEmoteLabels(),
        [](const QString &type) {
            return twitchPopupEmoteCategory(type);
        },
        [](const QString &type) {
            return type != u"hypetrain";
        });
    ASSERT_EQ(groups.size(), 2U);
    EXPECT_EQ(groups[0].title, u"Default emotes"_s);
    EXPECT_EQ(groups[1].title, u"Other emotes"_s);
    EXPECT_EQ(groups[0].emotes,
              (std::vector<QString>{u"globals"_s, u"smilies"_s}));
    EXPECT_EQ(groups[1].emotes, (std::vector<QString>{u"prime"_s}));
}

// satorino: pin the same production labels/classifier consumed by all 7TV paths.
TEST(EmotePopupGroups, SevenTvZeroWidthFirst)
{
    EXPECT_EQ(sevenTvPopupEmoteLabels()[0], u"Zero-width emotes"_s);
    EXPECT_EQ(sevenTvPopupEmoteLabels()[1], u"Emotes"_s);
    EXPECT_EQ(sevenTvPopupEmoteGroup(true), 0U);
    EXPECT_EQ(sevenTvPopupEmoteGroup(false), 1U);
}

TEST(EmotePopupGroups, TwitchSubscriptionMetadataUsesExplicitHelixValues)
{
    using Format = TwitchPopupEmoteFormat;
    using Tier = TwitchPopupSubscriptionTier;
    EXPECT_EQ(twitchPopupEmoteFormat(QJsonArray{u"static"_s}), Format::Static);
    EXPECT_EQ(twitchPopupEmoteFormat(QJsonArray{u"animated"_s}), Format::Animated);
    EXPECT_EQ(twitchPopupEmoteFormat(QJsonArray{u"static"_s, u"animated"_s}),
              Format::Animated);
    EXPECT_EQ(twitchPopupEmoteFormat(QJsonArray{}), Format::Unknown);
    EXPECT_EQ(twitchPopupEmoteFormat(QJsonArray{42, u"new-format"_s}),
              Format::Unknown);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"subscriptions", u"1000"), Tier::Tier1);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"subscriptions", u"2000"), Tier::Tier2);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"subscriptions", u"3000"), Tier::Tier3);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"subscriptions", u""), Tier::Unknown);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"subscriptions", u"9999"), Tier::Unknown);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"follower", u"2000"), Tier::Unknown);
    EXPECT_EQ(twitchPopupSubscriptionTier(u"bitstier", u"3000"), Tier::Unknown);
}

TEST(EmotePopupGroups, TwitchSubscriptionGroupsKeepTierFormatAndSearchOrder)
{
    using Format = TwitchPopupEmoteFormat;
    using Tier = TwitchPopupSubscriptionTier;
    struct SubEntry {
        QString name;
        Tier tier;
        Format format;
        QString tag;
    };
    const std::vector<SubEntry> emotes{
        {u"Alpha"_s, Tier::Tier3, Format::Static, u"wave"_s},
        {u"Bravo"_s, Tier::Tier1, Format::Static, u"wave"_s},
        {u"Charlie"_s, Tier::Tier1, Format::Animated, u"wave"_s},
        {u"Delta"_s, Tier::Tier2, Format::Animated, u"other"_s},
        {u"Echo"_s, Tier::Tier2, Format::Static, u"other"_s},
        {u"Foxtrot"_s, Tier::Tier1, Format::Animated, u"wave"_s},
        {u"Golf"_s, Tier::Tier3, Format::Animated, u"other"_s},
        {u"Hotel"_s, Tier::Unknown, Format::Animated, u"other"_s},
        {u"India"_s, Tier::Unknown, Format::Static, u"other"_s},
        {u"Juliet"_s, Tier::Tier2, Format::Unknown, u"other"_s},
        {u"Kilo"_s, Tier::Unknown, Format::Unknown, u"other"_s},
    };
    const auto classify = [](const SubEntry &emote) {
        return twitchPopupSubscriberGroup(emote.tier, emote.format);
    };
    const auto &labels = twitchPopupSubscriberLabels();
    const auto allGroups =
        groupEmotePopup(emotes, labels, classify, [](const SubEntry &) {
            return true;
        });

    QStringList titles;
    for (const auto &group : allGroups)
    {
        titles.push_back(group.title.rowTitle);
    }
    EXPECT_EQ(titles, (QStringList{
                          u"Tier 1 · Animated"_s, u"Tier 1 · Static"_s,
                          u"Tier 2 · Animated"_s, u"Tier 2 · Static"_s,
                          u"Tier 2 · Other emotes"_s, u"Tier 3 · Animated"_s,
                          u"Tier 3 · Static"_s, u"Animated"_s, u"Static"_s,
                          u"Other emotes"_s,
                      }));

    const auto filtered =
        groupEmotePopup(emotes, labels, classify, [](const SubEntry &emote) {
            return emote.name.contains(u"o", Qt::CaseInsensitive) &&
                   emote.tag == u"wave";
        });
    ASSERT_EQ(filtered.size(), 2U);
    EXPECT_EQ(filtered[0].title.rowTitle, u"Tier 1 · Animated"_s);
    ASSERT_EQ(filtered[0].emotes.size(), 1U);
    EXPECT_EQ(filtered[0].emotes.front().name, u"Foxtrot"_s);
    EXPECT_EQ(filtered[1].title.rowTitle, u"Tier 1 · Static"_s);
    EXPECT_EQ(filtered[1].emotes.front().name, u"Bravo"_s);

    ASSERT_FALSE(allGroups.empty());
    ASSERT_EQ(allGroups[0].emotes.size(), 2U);
    EXPECT_EQ(allGroups[0].emotes[0].name, u"Charlie"_s);
    EXPECT_EQ(allGroups[0].emotes[1].name, u"Foxtrot"_s);

    EXPECT_TRUE(groupEmotePopup(emotes, labels, classify, [](const SubEntry &) {
                    return false;
                }).empty());
}

TEST(EmotePopupGroups, TwitchBitsBypassSubscriberSubsections)
{
    using Section = TwitchPopupEmoteSection;
    EXPECT_EQ(twitchPopupEmoteSection(true, true), Section::Bits);
    EXPECT_EQ(twitchPopupEmoteSection(true, false), Section::Subscriber);
    EXPECT_EQ(twitchPopupEmoteSection(false, false), Section::Global);
}

TEST(EmotePopupGroups, TwitchSubscriberLayoutsKeepOrderAndHideEmptyParts)
{
    using Tier = TwitchPopupSubscriptionTier;
    using Format = TwitchPopupEmoteFormat;
    using Layout = TwitchPopupFormatLayout;
    struct Entry {
        int id;
        Tier tier;
        Format format;
    };
    const std::vector<Entry> emotes{
        {1, Tier::Tier3, Format::Static},
        {2, Tier::Unknown, Format::Animated},
        {3, Tier::Tier1, Format::Static},
        {4, Tier::Tier2, Format::Unknown},
        {5, Tier::Tier1, Format::Animated},
        {6, Tier::Unknown, Format::Unknown},
        {7, Tier::Tier1, Format::Animated},
    };

    struct Row {
        QString section;
        QString heading;
        std::vector<int> ids;
        bool operator==(const Row &) const = default;
    };
    struct TestCase {
        TwitchPopupSubscriberGrouping grouping;
        std::vector<Row> all;
        std::vector<Row> search;
    };
    const auto other = u"Other emotes"_s;
    const auto t1 = u"Tier 1"_s;
    const auto t2 = u"Tier 2"_s;
    const auto t3 = u"Tier 3"_s;
    const auto animated = u"Animated"_s;
    const auto still = u"Static"_s;
    const std::array<TestCase, 8> cases{{
        {{true, Layout::SeparateSections},
         {{{}, u"Tier 1 · Animated"_s, {5, 7}}, {{}, u"Tier 1 · Static"_s, {3}},
          {{}, u"Tier 2 · Other emotes"_s, {4}}, {{}, u"Tier 3 · Static"_s, {1}},
          {other, animated, {2}}, {other, other, {6}}},
         {{{}, u"Tier 1 · Animated"_s, {5}}, {{}, u"Tier 2 · Other emotes"_s, {4}},
          {{}, u"Tier 3 · Static"_s, {1}}, {other, animated, {2}}}},
        {{false, Layout::SeparateSections},
         {{{}, animated, {2, 5, 7}}, {{}, still, {1, 3}}, {{}, other, {4, 6}}},
         {{{}, animated, {2, 5}}, {{}, still, {1}}, {{}, other, {4}}}},
        {{true, Layout::Mixed},
         {{t1, {}, {3, 5, 7}}, {t2, {}, {4}}, {t3, {}, {1}}, {other, {}, {2, 6}}},
         {{t1, {}, {5}}, {t2, {}, {4}}, {t3, {}, {1}}, {other, {}, {2}}}},
        {{false, Layout::Mixed},
         {{{}, {}, {1, 2, 3, 4, 5, 6, 7}}},
         {{{}, {}, {1, 2, 4, 5}}}},
        {{true, Layout::StaticOnTop},
         {{t1, {}, {3}}, {t1, {}, {5, 7}}, {t2, {}, {4}}, {t3, {}, {1}},
          {other, {}, {2}}, {other, {}, {6}}},
         {{t1, {}, {5}}, {t2, {}, {4}}, {t3, {}, {1}}, {other, {}, {2}}}},
        {{false, Layout::StaticOnTop},
         {{{}, {}, {1, 3}}, {{}, {}, {2, 5, 7}}, {{}, {}, {4, 6}}},
         {{{}, {}, {1}}, {{}, {}, {2, 5}}, {{}, {}, {4}}}},
        {{true, Layout::AnimatedOnTop},
         {{t1, {}, {5, 7}}, {t1, {}, {3}}, {t2, {}, {4}}, {t3, {}, {1}},
          {other, {}, {2}}, {other, {}, {6}}},
         {{t1, {}, {5}}, {t2, {}, {4}}, {t3, {}, {1}}, {other, {}, {2}}}},
        {{false, Layout::AnimatedOnTop},
         {{{}, {}, {2, 5, 7}}, {{}, {}, {1, 3}}, {{}, {}, {4, 6}}},
         {{{}, {}, {2, 5}}, {{}, {}, {1}}, {{}, {}, {4}}}},
    }};

    for (const auto &test : cases)
    {
        SCOPED_TRACE(testing::Message()
                     << "splitByTier=" << test.grouping.splitByTier
                     << ", formatLayout="
                     << static_cast<int>(test.grouping.formatLayout));
        const auto rowsFor = [&](auto matches) {
            const auto groups = groupTwitchPopupSubscriberEmotes(
                emotes, test.grouping,
                [](const Entry &emote) {
                    return std::pair{emote.tier, emote.format};
                },
                matches);
            std::vector<Row> rows;
            for (const auto &group : groups)
            {
                Row row{group.title.sectionTitle, group.title.rowTitle, {}};
                for (const auto &emote : group.emotes)
                {
                    row.ids.push_back(emote.id);
                }
                rows.push_back(std::move(row));
            }
            return rows;
        };
        EXPECT_EQ(rowsFor([](const Entry &) { return true; }), test.all);
        EXPECT_EQ(rowsFor([](const Entry &emote) {
                      return emote.id != 3 && emote.id != 6 && emote.id != 7;
                  }),
                  test.search);
        EXPECT_EQ(rowsFor([](const Entry &emote) {
                      return emote.format == Format::Static && emote.id == 1;
                  }).size(), 1U);
        EXPECT_EQ(rowsFor([](const Entry &emote) {
                      return emote.format == Format::Animated && emote.id == 5;
                  }).size(), 1U);
        EXPECT_TRUE(rowsFor([](const Entry &) { return false; }).empty());
    }
}

TEST(EmotePopupGroups, UnknownTierOnlyBlocksUseTheSameLayoutWithTiersOnOrOff)
{
    using Tier = TwitchPopupSubscriptionTier;
    using Format = TwitchPopupEmoteFormat;
    using Layout = TwitchPopupFormatLayout;
    const std::vector formats{Format::Static, Format::Animated,
                              Format::Unknown, Format::Static};
    const auto metadata = [](Format format) {
        return std::pair{Tier::Unknown, format};
    };
    const auto matches = [](Format) {
        return true;
    };

    for (const auto layout : {Layout::Mixed, Layout::SeparateSections,
                              Layout::StaticOnTop, Layout::AnimatedOnTop})
    {
        SCOPED_TRACE(static_cast<int>(layout));
        const auto tiersOn = groupTwitchPopupSubscriberEmotes(
            formats, {true, layout}, metadata, matches);
        const auto tiersOff = groupTwitchPopupSubscriberEmotes(
            formats, {false, layout}, metadata, matches);
        ASSERT_FALSE(tiersOff.empty());
        ASSERT_EQ(tiersOn.size(), tiersOff.size());
        for (std::size_t i = 0; i < tiersOn.size(); ++i)
        {
            EXPECT_TRUE(tiersOn[i].title.sectionTitle.isEmpty());
            EXPECT_EQ(tiersOn[i].title.rowTitle, tiersOff[i].title.rowTitle);
            EXPECT_EQ(tiersOn[i].emotes, tiersOff[i].emotes);
        }
    }
}

TEST(EmotePopupGroups, FilteringDecidesWhetherVisibleEmotesNeedTierSections)
{
    using Tier = TwitchPopupSubscriptionTier;
    using Format = TwitchPopupEmoteFormat;
    const std::vector tiers{Tier::Tier2, Tier::Unknown};
    const auto metadata = [](Tier tier) {
        return std::pair{tier, Format::Animated};
    };

    const auto mixed = groupTwitchPopupSubscriberEmotes(
        tiers, {}, metadata, [](Tier) {
            return true;
        });
    ASSERT_EQ(mixed.size(), 2U);
    EXPECT_TRUE(mixed[0].title.sectionTitle.isEmpty());
    EXPECT_EQ(mixed[0].title.rowTitle, u"Tier 2 · Animated"_s);
    EXPECT_EQ(mixed[1].title.sectionTitle, u"Other emotes"_s);
    EXPECT_EQ(mixed[1].title.rowTitle, u"Animated"_s);
    EXPECT_EQ(mixed[1].emotes, (std::vector{Tier::Unknown}));

    const auto unknownOnly = groupTwitchPopupSubscriberEmotes(
        tiers, {}, metadata, [](Tier tier) {
            return tier == Tier::Unknown;
        });
    ASSERT_EQ(unknownOnly.size(), 1U);
    EXPECT_TRUE(unknownOnly[0].title.sectionTitle.isEmpty());
    EXPECT_EQ(unknownOnly[0].title.rowTitle, u"Animated"_s);
    EXPECT_EQ(unknownOnly[0].emotes, mixed[1].emotes);

    EXPECT_TRUE(groupTwitchPopupSubscriberEmotes(
                    tiers, {}, metadata, [](Tier) {
                        return false;
                    }).empty());
}

TEST(EmotePopupGroups, ViewportLoadsPartialRowsAndSkipsHiddenRows)
{
    const QRectF viewport(0, 0, 300, 500);
    const QRectF cell(4, 0, 28, 28);
    EXPECT_FALSE(popupEmoteVisible(cell.translated(0, -28), viewport));
    EXPECT_TRUE(popupEmoteVisible(cell.translated(0, -27.5), viewport));
    EXPECT_TRUE(popupEmoteVisible(cell.translated(0, 499.5), viewport));
    EXPECT_FALSE(popupEmoteVisible(cell.translated(0, 500), viewport));
    EXPECT_FALSE(popupEmoteVisible(cell, {}));
}

TEST(EmotePopupGroups, ScrollExposesOnlyTheNextRowsOfALargeSection)
{
    const QRectF viewport(0, 0, 300, 300);
    for (int first : {0, 1200, 4900})
    {
        int visible = 0;
        for (int i = 0; i < 5000; ++i)
        {
            const QRectF rect(i % 10 * 30, (i / 10 - first / 10) * 30, 28, 28);
            visible += popupEmoteVisible(rect, viewport);
        }
        EXPECT_EQ(visible, 100);
    }
}

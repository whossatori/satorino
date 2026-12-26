// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "util/BadgeFarm.hpp"

#include "Test.hpp"

#include <QDateTime>
#include <QJsonDocument>

using namespace chatterino::satorino;
using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MINUTE = 60'000;
constexpr qint64 DAY = 24 * 60 * MINUTE;
const qint64 NOW =
    QDateTime::fromString(u"2026-12-26T12:00:00Z"_s, Qt::ISODate)
        .toMSecsSinceEpoch();

QJsonObject json(const QString &text)
{
    const auto document = QJsonDocument::fromJson(text.toUtf8());
    EXPECT_TRUE(document.isObject());
    return document.object();
}

/// An event with one badge
QJsonObject catalog(const QString &objectives,
                    const QString &extra = u"\"cost\": \"free\""_s)
{
    return json(
        uR"({"data": [{
            "start_at_date": "2026-12-20", "start_at_time": "10:00",
            "end_at_date": "2026-12-31", "end_at_time": "10:00",
            "twitch_global_badges": [{
                "current": {"set_id": "party", "version": {
                    "id": "1", "title": "Event - Party",
                    "image_url_4x": "https://static-cdn.jtvnw.net/a/3"}},
                "availability": [{
                    "scope": "global", "categories": [
                        {"game": {"id": "42", "name": "Chess"}}],
                    "channels": null, "channel_count": null, %1,
                    "objectives": %2}]
            }]}]})"_s.arg(extra, objectives));
}

FarmBadge badge(const QString &objectives,
                const QString &extra = u"\"cost\": \"free\""_s)
{
    const auto badges = parseFarmCatalog(catalog(objectives, extra), NOW);
    EXPECT_TRUE(badges.has_value());
    EXPECT_EQ(badges->size(), 1);
    return badges->empty() ? FarmBadge{} : badges->front();
}

const QString SINGLE =
    uR"([[{"type": "twitch_watch", "minutes": 60, "days": null}]])"_s;
const QString DAILY =
    uR"([[{"type": "twitch_watch", "minutes": 20, "days": 3}]])"_s;

QJsonArray dailyCampaign(const QString &self)
{
    return {json(uR"({"id": "c", "rewardGroups": [{
        "id": "g", "track": "t", "lane": "l",
        "progressCriteria": {"requirementType": "WATCH",
            "requirements": {"minutesWatched": 20, "subs": 0, "turboSubs": 0},
            "repeatableConfig": {"repeatableTimes": 3,
                "resetIntervalSeconds": 86400,
                "shouldCompleteAllRepeatsToEarn": true}},
        "self": {"status": "IN_PROGRESS", "hasPreconditionsMet": true, %1},
        "rewards": [{"distributionType": "BADGE", "pool": null,
            "dropDetail": {"badge": {"setID": "party", "version": "1"}}}]
    }]})"_s.arg(self))};
}

QJsonArray dropCampaign(int minutes, int watched)
{
    return {json(uR"({"id": "c", "game": {"id": "42"}, "timeBasedDrops": [{
        "id": "d", "startAt": "2026-12-20T00:00:00Z",
        "endAt": "2026-12-31T00:00:00Z", "requiredMinutesWatched": %1,
        "self": {"currentMinutesWatched": %2, "isClaimed": false,
            "hasPreconditionsMet": true},
        "benefitEdges": [{"benefit": {"name": "Party Badge"}}]
    }]})"_s.arg(minutes)
                     .arg(watched))};
}

FarmState state(const FarmBadge &badge, const QJsonArray &campaigns = {},
                const QSet<QString> &owned = {}, qint64 now = NOW,
                qint64 doneWindow = 0)
{
    return evaluateFarmBadge(badge, owned, campaigns, doneWindow, now);
}

}  // namespace

TEST(BadgeFarm, ReadsWatchBadges)
{
    const auto single = badge(SINGLE);
    EXPECT_EQ(single.key, u"party:1"_s);
    EXPECT_EQ(single.minutes, 60);
    EXPECT_EQ(single.days, 0);
    EXPECT_EQ(single.categories, QStringList{u"42"_s});
    EXPECT_TRUE(single.rewardNames.contains(u"party badge"_s));
    EXPECT_FALSE(single.image.isEmpty());

    EXPECT_EQ(badge(DAILY).days, 3);

    // Several stages add up.
    const auto staged = badge(
        uR"([[{"type": "twitch_watch", "minutes": 20, "days": null,
               "end_at_date": "2026-12-28", "end_at_time": "06:00"}],
             [{"type": "twitch_watch", "minutes": 20, "days": 2}]])"_s);
    EXPECT_EQ(staged.days, 3);
    ASSERT_EQ(staged.stages.size(), 1);
    EXPECT_EQ(staged.stages[0].days, 1);
}

TEST(BadgeFarm, SkipsBadgesThatWatchingCannotEarn)
{
    const auto count = [](const QString &objectives, const QString &extra) {
        return parseFarmCatalog(catalog(objectives, extra), NOW)->size();
    };
    const auto free = u"\"cost\": \"free\""_s;
    EXPECT_EQ(count(SINGLE, free), 1);
    EXPECT_EQ(count(uR"([[{"type": "twitch_subscription"}]])"_s, free), 0);
    EXPECT_EQ(count(uR"([[{"type": "something_new"}]])"_s, free), 0);
    EXPECT_EQ(count(SINGLE, u"\"cost\": \"paid\""_s), 0);
    EXPECT_EQ(count(SINGLE, free % u", \"revocable\": true"), 0);
    EXPECT_EQ(count(SINGLE, free % u", \"hidden\": true"), 0);
    EXPECT_EQ(count(SINGLE, free % u", \"chance_denominator\": 100"), 0);

    EXPECT_TRUE(parseFarmCatalog(catalog(SINGLE), NOW + 10 * DAY)->empty());
    EXPECT_FALSE(parseFarmCatalog({}, NOW).has_value());
}

TEST(BadgeFarm, FollowsDrops)
{
    const auto party = badge(SINGLE);
    EXPECT_EQ(state(party).status, FarmStatus::Ready);
    EXPECT_FALSE(state(party).started);

    const auto started = state(party, dropCampaign(60, 14));
    EXPECT_EQ(started.status, FarmStatus::Ready);
    EXPECT_TRUE(started.started);
    EXPECT_EQ(started.totalWatched(), 14);
    EXPECT_EQ(farmText(started), u"46 minutes left"_s);

    // Twitch knows better than the list.
    EXPECT_EQ(state(party, dropCampaign(30, 14)).requiredMinutes, 30);

    EXPECT_EQ(state(party, dropCampaign(60, 60)).status, FarmStatus::Finishing);
    EXPECT_EQ(state(party, {}, {u"party:1"_s}).status, FarmStatus::Owned);
}

TEST(BadgeFarm, FollowsDays)
{
    const auto party = badge(DAILY);
    const auto open = dailyCampaign(
        uR"("currentMinutesWatched": 5, "grantCount": 1,
            "currentWindow": {"startedAt": "2026-12-26T10:00:00Z",
                              "expiresAt": "2026-12-27T10:00:00Z"})"_s);
    const auto today = state(party, open);
    EXPECT_EQ(today.status, FarmStatus::Ready);
    EXPECT_EQ(today.completedDays, 1);
    EXPECT_EQ(today.totalWatched(), 25);
    EXPECT_EQ(today.totalRequired(), 60);
    EXPECT_EQ(farmText(today), u"Day 2 of 3, 15 minutes left today"_s);

    // The day is known to be done.
    const auto windowEnd = NOW + 22 * 60 * MINUTE;
    const auto waiting = state(party, open, {}, NOW, windowEnd);
    EXPECT_EQ(waiting.status, FarmStatus::WaitingForDay);
    EXPECT_EQ(waiting.until, windowEnd);

    const auto done = dailyCampaign(
        uR"("currentMinutesWatched": 20, "grantCount": 3)"_s);
    EXPECT_EQ(state(party, done).status, FarmStatus::Finishing);
    EXPECT_EQ(state(party, done).totalWatched(), 60);
}

TEST(BadgeFarm, KnowsWhenItIsTooLate)
{
    const auto end = badge(SINGLE).endsAt;
    EXPECT_EQ(state(badge(SINGLE), {}, {}, end - 63 * MINUTE).status,
              FarmStatus::Ready);
    EXPECT_EQ(state(badge(SINGLE), {}, {}, end - 61 * MINUTE).status,
              FarmStatus::TooLate);
    // Three days need the time between them.
    EXPECT_EQ(state(badge(DAILY), {}, {}, end - 3 * DAY).status,
              FarmStatus::Ready);
    EXPECT_EQ(state(badge(DAILY), {}, {}, end - DAY).status,
              FarmStatus::TooLate);
}

TEST(BadgeFarm, NeedsEarlierBadges)
{
    const auto party = badge(
        uR"([[{"type": "twitch_unlock", "twitch_global_chat_badges": [
                {"set_id": "first", "version": {"id": "1"}}]}],
             [{"type": "twitch_watch", "minutes": 20, "days": 3}]])"_s,
        u"\"cost\": \"paid\""_s);
    EXPECT_EQ(state(party).status, FarmStatus::Locked);
    EXPECT_EQ(state(party, {}, {u"first:1"_s}).status, FarmStatus::Ready);
}

TEST(BadgeFarm, FindsStreamsWithTheDrop)
{
    const auto party = badge(SINGLE);
    const FarmStream stream{
        .channelId = u"1"_s, .login = u"a"_s, .categoryId = u"42"_s};
    EXPECT_TRUE(streamHasFarmDrop(party, stream, dropCampaign(60, 0), {}, NOW));
    EXPECT_TRUE(streamHasFarmDrop(party, stream, {}, dropCampaign(60, 5), NOW));
    EXPECT_FALSE(streamHasFarmDrop(party, stream, {}, {}, NOW));

    auto other = stream;
    other.categoryId = u"7"_s;
    EXPECT_FALSE(streamHasFarmDrop(party, other, dropCampaign(60, 0), {}, NOW));
}

TEST(BadgeFarm, ReadsPlaylists)
{
    const QUrl base(u"https://usher.ttvnw.net/a.m3u8"_s);
    const auto master = u"#EXTM3U\n"
                        "#EXT-X-STREAM-INF:BANDWIDTH=9000,RESOLUTION=2x2\n"
                        "https://a.ttvnw.net/big.m3u8\n"
                        "#EXT-X-STREAM-INF:BANDWIDTH=300,RESOLUTION=1x1\n"
                        "https://a.ttvnw.net/small.m3u8\n"
                        "#EXT-X-STREAM-INF:BANDWIDTH=1,RESOLUTION=1x1\n"
                        "https://example.com/other.m3u8\n"_s;
    EXPECT_EQ(farmVariant(master, base),
              QUrl(u"https://a.ttvnw.net/small.m3u8"_s));

    const auto media = u"#EXTM3U\n#EXTINF:2.0,live\n1.ts\n"
                       "#EXTINF:2.0,live\nhttps://example.com/2.ts\n"_s;
    EXPECT_EQ(farmSegments(media, base),
              std::vector<QUrl>{QUrl(u"https://usher.ttvnw.net/1.ts"_s)});
    EXPECT_TRUE(farmSegments(media % u"#EXT-X-ENDLIST\n", base).empty());
}

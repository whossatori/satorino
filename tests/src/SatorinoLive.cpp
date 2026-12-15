// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "util/SatorinoLive.hpp"

#include "common/network/NetworkPrivate.hpp"
#include "common/network/NetworkResult.hpp"
#include "Test.hpp"

#include <QJsonArray>
#include <QUrl>

using namespace chatterino;
using namespace chatterino::satorino;

namespace {
// Synthetic pieces only, never a real configured webhook or credential.
QString endpoint(const QString &host, const QString &scheme = "https",
                 const QString &path = "/api/webhooks/1/synthetic-test-token")
{
    QUrl value;
    value.setScheme(scheme);
    value.setHost(host);
    value.setPath(path);
    return value.toString();
}
}  // namespace

TEST(SatorinoLive, GamesAreExactTrimmedAndCaseInsensitive)
{
    EXPECT_TRUE(
        gameMatches("  Just Chatting \n\n  Minecraft \r\n", " minecraft "));
    EXPECT_FALSE(gameMatches("Minecraft", "Minecraft Dungeons"));
    EXPECT_FALSE(gameMatches("Minecraft Dungeons", "Minecraft"));
    EXPECT_FALSE(gameMatches(" \n\t", "Minecraft"));
    EXPECT_FALSE(gameMatches("Minecraft", ""));
}

TEST(SatorinoLive, GamesMatchIdsAndUnicodeCanonicalNames)
{
    EXPECT_TRUE(gameMatches("509658", "Just Chatting", "509658"));
    EXPECT_TRUE(gameMatches(QString::fromUtf8("POKÉMON"),
                            QString::fromUtf8("Poke\xCC\x81mon")));
    EXPECT_TRUE(
        gameMatches(QString::fromUtf8("日本語"), QString::fromUtf8("日本語")));
    EXPECT_FALSE(
        gameMatches(QString::fromUtf8("日本語"), QString::fromUtf8("日本")));
}

TEST(SatorinoLive, IndicatorPriorityIsOfflineThenGameDot)
{
    EXPECT_EQ(liveIndicator(false, true), LiveIndicator::None);
    EXPECT_EQ(liveIndicator(true, true), LiveIndicator::Game);
    EXPECT_EQ(liveIndicator(true, false), LiveIndicator::Dot);
}

TEST(SatorinoLive, FirstObservationIsNeverAnEvent)
{
    GoLiveTracker tracker;
    EXPECT_FALSE(tracker.observe("already_live", true, "stream1", 0));
    EXPECT_FALSE(tracker.observe("offline", false, {}, 0));
    EXPECT_FALSE(tracker.observe("already_live", true, "stream1", 1000));
}

TEST(SatorinoLive, OfflineToLiveNotifiesOnceAcrossSources)
{
    GoLiveTracker tracker;
    EXPECT_FALSE(tracker.observe("test_streamer", false, {}, 0));
    EXPECT_TRUE(tracker.observe(" TEST_STREAMER ", true, "stream1", 1000));
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream1", 2000));
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream2", 3000));
}

TEST(SatorinoLive, ReconnectAndSameStreamNeverNotify)
{
    GoLiveTracker tracker;
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream1", 0));
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream1", 1));
    EXPECT_FALSE(tracker.observe("test_streamer", false, {}, 2));
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream1",
                                 GoLiveTracker::COOLDOWN_MS + 3));
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream1",
                                 GoLiveTracker::COOLDOWN_MS + 4));
}

TEST(SatorinoLive, CooldownSuppressesFlappingAndAllowsLaterNewStream)
{
    GoLiveTracker tracker;
    tracker.observe("test_streamer", false, {}, 0);
    EXPECT_TRUE(tracker.observe("test_streamer", true, "stream1", 1000));
    tracker.observe("test_streamer", false, {}, 2000);
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream2", 3000));
    tracker.observe("test_streamer", false, {}, 4000);
    EXPECT_TRUE(tracker.observe("test_streamer", true, "stream3",
                                GoLiveTracker::COOLDOWN_MS + 1000));
}

TEST(SatorinoLive, MissingStreamIdAndInvalidLoginCannotNotify)
{
    GoLiveTracker tracker;
    tracker.observe("test_streamer", false, {}, 0);
    EXPECT_FALSE(tracker.observe("test_streamer", true, {}, 1000));
    EXPECT_FALSE(tracker.observe("bad/login", true, "id", 1000));
    EXPECT_FALSE(tracker.observe("", true, "id", 1000));
}

TEST(SatorinoLive, RemovingWatcherResetsItsBaseline)
{
    GoLiveTracker tracker;
    tracker.observe("test_streamer", false, {}, 0);
    tracker.retain({});
    EXPECT_FALSE(tracker.observe("test_streamer", true, "stream1", 1000));
}

TEST(SatorinoLive, EvictionIsBoundedAndNewObservationsStaySilent)
{
    GoLiveTracker tracker;
    for (int i = 0; i < GoLiveTracker::MAX_STREAMERS + 1; ++i)
    {
        EXPECT_FALSE(
            tracker.observe("streamer" + QString::number(i), false, {}, i));
    }
    EXPECT_FALSE(tracker.observe("streamer0", true, "stream1", 1000));
}

TEST(SatorinoLive, WebhookAcceptsOnlyApprovedHttpsHostsAndPaths)
{
    for (const auto &host :
         {"discord.com", "discordapp.com", "ptb.discord.com",
          "canary.discord.com", "ptb.discordapp.com", "canary.discordapp.com"})
    {
        EXPECT_TRUE(discordWebhookValid(endpoint(host)));
    }
    for (const auto &host :
         {"discord.com.example.invalid", "notdiscord.com",
          "discord.example.invalid", "localhost", "127.0.0.1"})
    {
        EXPECT_FALSE(discordWebhookValid(endpoint(host)));
    }
    EXPECT_FALSE(discordWebhookValid(endpoint("discord.com", "http")));
    EXPECT_FALSE(discordWebhookValid(endpoint("discord.com", "https", "/")));
    EXPECT_FALSE(discordWebhookValid(
        endpoint("discord.com", "https", "/api/webhooks/")));
    EXPECT_FALSE(discordWebhookValid(
        endpoint("discord.com", "https", "/api/webhooks/1")));
    EXPECT_FALSE(discordWebhookValid(
        endpoint("discord.com", "https", "/api/webhooks/../other/token")));
    EXPECT_FALSE(discordWebhookValid("garbage"));
    EXPECT_FALSE(discordWebhookValid(endpoint(
        "discord.com", "https", "/api/webhooks/1/" + QString(5000, 'x'))));
}

TEST(SatorinoLive, WebhookRejectsCredentialsNonstandardPortsAndFragments)
{
    auto url = QUrl(endpoint("discord.com"));
    url.setUserName("other");
    EXPECT_FALSE(discordWebhookValid(url.toString()));
    url.setUserName({});
    url.setPort(8443);
    EXPECT_FALSE(discordWebhookValid(url.toString()));
    url.setPort(443);
    EXPECT_TRUE(discordWebhookValid(url.toString()));
    url.setFragment("fragment");
    EXPECT_FALSE(discordWebhookValid(url.toString()));
}

TEST(SatorinoLive, FormattingPreservesLinkAndDisablesAllMentions)
{
    const auto result = liveWebhookMessage("test_streamer", "Display",
                                           "@everyone Title", "Game");
    EXPECT_EQ(result.value("content").toString(),
              "Display is live: @everyone Title — Game "
              "https://twitch.tv/test_streamer");
    EXPECT_TRUE(result.value("allowed_mentions")
                    .toObject()
                    .value("parse")
                    .toArray()
                    .isEmpty());
    EXPECT_TRUE(liveWebhookMessage("bad/login", "", "", "").isEmpty());
}

TEST(SatorinoLive, OnlyConfiguredDiscordUserCanBeMentioned)
{
    const QString id = "123456789012345678";
    const auto live = liveWebhookMessage(
        "test_streamer", "Display", "@everyone <@123> <@&456>", "Game", id);
    const auto test = discordWebhookMessage("Webhook test", id);
    for (const auto &result : {live, test})
    {
        EXPECT_TRUE(
            result.value("content").toString().startsWith("<@" + id + "> "));
        const auto mentions = result.value("allowed_mentions").toObject();
        EXPECT_EQ(mentions.value("parse").toArray(), QJsonArray{});
        EXPECT_EQ(mentions.value("users").toArray(), QJsonArray{id});
        EXPECT_FALSE(mentions.contains("roles"));
    }
}

TEST(SatorinoLive, InvalidDiscordUserIdsDoNotCreateMentions)
{
    EXPECT_TRUE(discordUserIdValid("18446744073709551615"));
    for (const QString id : {"", "0", "0123", "<@123>", "-123", "123 456",
                             "18446744073709551616", "@everyone"})
    {
        EXPECT_FALSE(discordUserIdValid(id));
        const auto result = discordWebhookMessage("Webhook test", id);
        EXPECT_EQ(result.value("content").toString(), "Webhook test");
        const auto mentions = result.value("allowed_mentions").toObject();
        EXPECT_EQ(mentions.value("parse").toArray(), QJsonArray{});
        EXPECT_FALSE(mentions.contains("users"));
    }
}

TEST(SatorinoLive, LongTitlesFitDiscordLimitWithoutCuttingSurrogates)
{
    const auto result =
        liveWebhookMessage("test_streamer", QString(3000, 'x'),
                           QString(4000, 'y'), "game", "123456789012345678");
    const auto content = result.value("content").toString();
    EXPECT_LE(content.size(), 2000);
    EXPECT_TRUE(content.startsWith("<@123456789012345678> "));
    EXPECT_TRUE(content.endsWith("https://twitch.tv/test_streamer"));
    QString unicode;
    const auto emoji = QString::fromUtf8("\xF0\x9F\x98\x80");
    for (int i = 0; i < 2000; ++i)
        unicode += emoji;
    const auto text =
        liveWebhookMessage("test_streamer", "Display", unicode, "Game")
            .value("content")
            .toString();
    EXPECT_LE(text.size(), 2000);
    EXPECT_EQ(QString::fromUtf8(text.toUtf8()), text);
    EXPECT_TRUE(result.value("allowed_mentions")
                    .toObject()
                    .value("parse")
                    .toArray()
                    .isEmpty());
}

TEST(SatorinoLive, RetryPolicyIsBoundedAndHonorsRetryAfter)
{
    const auto now = QDateTime::fromString("2026-11-04T12:00:00Z", Qt::ISODate);
    EXPECT_EQ(webhookRetryDelay(429, 0, "2.5", now), 2500);
    EXPECT_EQ(webhookRetryDelay(503, 1, {}, now), 2000);
    EXPECT_EQ(
        webhookRetryDelay(
            429, 0, now.addSecs(15).toString(Qt::RFC2822Date).toLatin1(), now),
        15000);
    EXPECT_FALSE(webhookRetryDelay(429, 2, "1", now));
    EXPECT_FALSE(webhookRetryDelay(400, 0, {}, now));
    EXPECT_FALSE(webhookRetryDelay(0, 0, {}, now));
    EXPECT_FALSE(webhookRetryDelay(429, 0, "3600", now));
    EXPECT_FALSE(webhookRetryDelay(429, 0, "garbage", now));
}

TEST(SatorinoLive, PrivateLogUrlAndRetryMetadata)
{
    NetworkData data;
    data.request.setUrl(QUrl(endpoint("discord.com")));
    data.sensitive = true;
    EXPECT_EQ(data.logUrl().scheme(), "redacted");
    EXPECT_FALSE(data.logUrl().toString().contains("synthetic-test-token"));
    const NetworkResult result(QNetworkReply::NoError, 204, {}, {}, "2");
    EXPECT_EQ(result.retryAfter(), "2");
}

TEST(SatorinoLive, OpenSplitsAreAdditiveAndShareABaseline)
{
    OpenChannels channels;
    QObject first;
    QObject second;
    EXPECT_EQ(channels.update(&first, {"Synthetic_A", "synthetic_b"}).size(), 2);
    EXPECT_TRUE(channels.update(&second, {"synthetic_a"}).empty());
    const QStringList manual{"synthetic_c", "synthetic_b"};
    EXPECT_EQ(channels.selected(manual, false), manual);
    EXPECT_EQ(channels.selected(manual, true).size(), 3);
    channels.update(&first, {});
    EXPECT_TRUE(channels.selected(manual, true).contains("synthetic_a"));
    channels.update(&second, {});
    EXPECT_EQ(channels.selected(manual, true), manual);
}

TEST(SatorinoLive, OpeningAndReopeningLiveSplitsIsSilent)
{
    GoLiveTracker tracker;
    OpenChannels channels;
    QObject split;
    const QString name = "synthetic_split";
    EXPECT_FALSE(tracker.observe(name, false, {}, 0));
    for (const auto &opened : channels.update(&split, {name}))
    {
        tracker.resetBaseline(opened);
    }
    EXPECT_FALSE(tracker.observe(name, true, "first", 1));
    EXPECT_FALSE(tracker.observe(name, false, {}, 2));
    EXPECT_TRUE(tracker.observe(name, true, "second", 3));
    channels.update(&split, {});
    tracker.retain(channels.selected({}, true));
    channels.update(&split, {name});
    EXPECT_FALSE(tracker.observe(name, true, "third", 4));
}

TEST(SatorinoLive, OpenOnlyDeliveryDoesNotChangeTheSavedSelection)
{
    QObject split;
    OpenChannels channels;
    channels.update(&split, {"synthetic_open"});
    EXPECT_TRUE(channels.selected({}, false).empty());
    EXPECT_TRUE(channels.selected({}, true).contains("synthetic_open"));
    channels.update(&split, {});
    EXPECT_TRUE(channels.selected({}, true).empty());
}

TEST(SatorinoLive, EventSwitchesAreIndependentAndRespectMaster)
{
    DiscordEvents events;
    EXPECT_FALSE(events.allows(LiveEvent::GoLive));
    events.enabled = true;
    EXPECT_TRUE(events.allows(LiveEvent::GoLive));
    EXPECT_FALSE(events.allows(LiveEvent::Title));
    EXPECT_FALSE(events.allows(LiveEvent::Offline));
    events.goLive = false;
    events.title = true;
    events.offline = true;
    EXPECT_FALSE(events.allows(LiveEvent::GoLive));
    EXPECT_TRUE(events.allows(LiveEvent::Title));
    EXPECT_TRUE(events.allows(LiveEvent::Offline));
    events.enabled = false;
    EXPECT_FALSE(events.allows(LiveEvent::Title));
    EXPECT_FALSE(events.allows(LiveEvent::Offline));
}

TEST(SatorinoLive, TitleChangesUseLastEditAndOriginalTitle)
{
    GoLiveTracker tracker;
    const auto see = [&](QString title, qint64 at) {
        return tracker.update("synthetic", {true, "stream", title, {}},
                              at, {}, true);
    };
    const auto first = see("A", 0);
    EXPECT_FALSE(first.goLive || first.offline || first.titlePending);
    EXPECT_TRUE(see("B", 1000).titlePending);
    EXPECT_TRUE(see("C", 31000).titlePending);
    EXPECT_TRUE(see("C", 61000).titlePending);
    int next = 0;
    EXPECT_TRUE(tracker.takeTitles(61000, next).empty());
    EXPECT_EQ(next, 30000);
    const auto changes = tracker.takeTitles(91000, next);
    ASSERT_EQ(changes.size(), 1);
    EXPECT_EQ(changes[0].before, "A");
    EXPECT_EQ(changes[0].after, "C");
    EXPECT_EQ(next, 0);
    EXPECT_TRUE(tracker.takeTitles(92000, next).empty());
    see("D", 93000);
    EXPECT_FALSE(see("C", 94000).titlePending);
    EXPECT_TRUE(tracker.takeTitles(160000, next).empty());
}

TEST(SatorinoLive, OfflineCancelsTitleAndUsesKnownDurationOnce)
{
    GoLiveTracker tracker;
    const auto start = QDateTime::fromSecsSinceEpoch(0, Qt::UTC);
    const auto now = start.addSecs(3720);
    tracker.update("synthetic", {true, "one", "A", start}, 0, now, true);
    tracker.update("synthetic", {true, "one", "B", {}}, 1000, now, true);
    const auto event = tracker.update("synthetic", {}, 2000, now, true);
    EXPECT_TRUE(event.offline);
    EXPECT_EQ(event.duration, 3720);
    EXPECT_TRUE(offlineMessage("synthetic", event.duration).endsWith("1h 2m"));
    EXPECT_FALSE(tracker.update("synthetic", {}, 3000, now, true).offline);
    int next = 0;
    EXPECT_TRUE(tracker.takeTitles(70000, next).empty());
    const auto live = tracker.update("synthetic", {true, "two", "C", {}},
                                     71000, now, true);
    EXPECT_TRUE(live.goLive);
    EXPECT_FALSE(live.titlePending);
    EXPECT_FALSE(tracker.update("synthetic", {}, 72000, now, true).duration);
}

TEST(SatorinoLive, TitleCannotSurviveSuppressionRemovalOrStreamReplacement)
{
    for (int mode = 0; mode < 4; ++mode)
    {
        GoLiveTracker tracker;
        tracker.update("synthetic", {true, "one", "A", {}}, 0, {}, true);
        tracker.update("synthetic", {true, "one", "B", {}}, 1, {}, true);
        switch (mode)
        {
            case 0:
                tracker.cancelTitles();
                break;
            case 1:
                tracker.retain({});
                break;
            case 2:
                tracker.update("synthetic", {true, "two", "C", {}}, 2, {}, true);
                break;
            case 3:
                tracker.update("synthetic", {true, "one", "C", {}}, 2, {}, false);
                break;
        }
        int next = 0;
        EXPECT_TRUE(tracker.takeTitles(70000, next).empty());
    }
}

TEST(SatorinoLive, EventPingAllowsOnlyOneExplicitTarget)
{
    const auto id = QString::number(42);
    const auto user = QString("<@%1>").arg(id);
    const auto role = QString("<@&%1>").arg(id);
    const auto mentions = [](const QString &ping) {
        return discordEventMessage("@everyone @here", ping)
            .value("allowed_mentions").toObject();
    };
    EXPECT_TRUE(discordPingValid(""));
    EXPECT_TRUE(discordPingValid(id));
    EXPECT_TRUE(discordPingValid(user));
    EXPECT_TRUE(discordPingValid(role));
    EXPECT_FALSE(discordPingValid(user + " " + role));
    EXPECT_FALSE(discordPingValid("prefix @everyone"));
    EXPECT_FALSE(discordPingValid("<@&>"));
    EXPECT_EQ(mentions(user).value("users").toArray(), QJsonArray{id});
    EXPECT_FALSE(mentions(user).contains("roles"));
    EXPECT_EQ(mentions(role).value("roles").toArray(), QJsonArray{id});
    EXPECT_FALSE(mentions(role).contains("users"));
    EXPECT_TRUE(mentions(role).value("parse").toArray().isEmpty());
    EXPECT_TRUE(mentions("").value("parse").toArray().isEmpty());
    for (const auto &ping : {QString("@here"), QString("@everyone")})
    {
        EXPECT_EQ(mentions(ping).value("parse").toArray(), QJsonArray{"everyone"});
        const auto body = discordEventMessage("@everyone @here", ping)
                              .value("content").toString();
        EXPECT_EQ(body.count("@everyone") + body.count("@here"), 1);
        EXPECT_TRUE(body.startsWith(ping));
    }
}

TEST(SatorinoLive, QueueDeadlineSurvivesFinalFailureAndIdle)
{
    WebhookPacing queue;
    const auto utc = QDateTime::currentDateTimeUtc();
    EXPECT_EQ(queue.waitMs(0), 0);
    EXPECT_FALSE(queue.completed(204, 0, {}, 100, utc));
    EXPECT_EQ(queue.waitMs(101), 499);
    EXPECT_TRUE(queue.completed(429, 0, "2.5", 600, utc));
    EXPECT_EQ(queue.waitMs(601), 2499);
    EXPECT_TRUE(queue.completed(429, 1, "3600", 3100, utc));
    EXPECT_EQ(queue.waitMs(3100), 3600000);
    EXPECT_FALSE(queue.completed(429, 2, "60", 3603100, utc));
    EXPECT_EQ(queue.waitMs(3603101), 59999);
    EXPECT_EQ(queue.waitMs(3663100), 0);
    EXPECT_TRUE(queue.completed(0, 0, {}, 3663100, utc));
    EXPECT_FALSE(queue.completed(0, 2, {}, 3673100, utc));
    EXPECT_FALSE(queue.completed(503, 2, {}, 3683100, utc));
    EXPECT_FALSE(queue.completed(403, 0, {}, 3693100, utc));
}

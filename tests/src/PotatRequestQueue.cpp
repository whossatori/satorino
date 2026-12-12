// SPDX-License-Identifier: MIT

#include "providers/potat/PotatCommands.hpp"
#include "providers/potat/PotatRequestQueue.hpp"

#include <gtest/gtest.h>

#include <limits>

namespace {

using namespace chatterino::potat::detail;

const auto WALL_TIME =
    QDateTime::fromString(QStringLiteral("2026-12-11T12:00:00Z"), Qt::ISODate);

TEST(PotatQueue, CoalescesDuplicatesWithoutDelayingTheFirstWindow)
{
    RequestQueue queue;
    const auto login = QStringLiteral("fixture_one");
    queue.enqueue({login, true}, 0);
    queue.enqueue({login, false}, 80);
    queue.enqueue({login, true}, 160);
    queue.enqueue({QStringLiteral("fixture_two"), true}, 200);
    EXPECT_EQ(queue.waitMs(249), 1);
    EXPECT_TRUE(queue.take(249).empty());

    const auto request = queue.take(250);
    ASSERT_EQ(request.size(), 2U);
    EXPECT_EQ(request[0].login, login);
    EXPECT_FALSE(request[0].useEtag);
    EXPECT_EQ(request[1].login, QStringLiteral("fixture_two"));
    EXPECT_FALSE(queue.contains(login));
    EXPECT_TRUE(queue.take(1500).empty());
    queue.finish();
    EXPECT_FALSE(queue.waitMs(1500));
}

TEST(PotatQueue, SplitsOversizedBacklogAndPacesEachRequest)
{
    RequestQueue queue;
    queue.enqueue({{}}, 0);
    for (size_t i = 0; i < 2 * MAX_USERS_PER_REQUEST + 1; ++i)
    {
        queue.enqueue({QStringLiteral("fixture_") + QString::number(i)}, 0);
    }

    auto request = queue.take(250);
    ASSERT_EQ(request.size(), 1U);
    EXPECT_TRUE(request.front().login.isEmpty());
    queue.finish();

    size_t nextLogin = 0;
    qint64 now = 1500;
    for (const size_t expected : {MAX_USERS_PER_REQUEST, MAX_USERS_PER_REQUEST,
                                  size_t{1}})
    {
        EXPECT_TRUE(queue.take(now - 1).empty());
        request = queue.take(now);
        ASSERT_EQ(request.size(), expected);
        for (const auto &lookup : request)
        {
            EXPECT_EQ(lookup.login,
                      QStringLiteral("fixture_") + QString::number(nextLogin++));
        }
        queue.finish();
        now += 1250;
    }
    EXPECT_FALSE(queue.waitMs(now));
}

TEST(PotatQueue, IndividualRetryRemainsSeparateFromOtherQueuedLookups)
{
    RequestQueue queue;
    const auto login = QStringLiteral("fixture_retry");
    queue.enqueue({login, true, false}, 0);
    queue.enqueue({login}, 0);
    queue.enqueue({QStringLiteral("fixture_other")}, 0);
    const auto retry = queue.take(250);
    ASSERT_EQ(retry.size(), 1U);
    EXPECT_EQ(retry.front().login, login);
    EXPECT_FALSE(retry.front().allowBatch);
    queue.finish();

    const auto next = queue.take(1500);
    ASSERT_EQ(next.size(), 1U);
    EXPECT_EQ(next.front().login, QStringLiteral("fixture_other"));
}

TEST(PotatQueue, ParsesRetryAfterSecondsAndHttpDate)
{
    ASSERT_TRUE(WALL_TIME.isValid());
    EXPECT_EQ(retryAfterMs(" 61 ", WALL_TIME), 61000);
    EXPECT_EQ(retryAfterMs("0", WALL_TIME), 0);
    EXPECT_EQ(retryAfterMs("Fri, 11 Dec 2026 12:01:17 GMT", WALL_TIME), 77000);
    EXPECT_EQ(retryAfterMs("Fri, 11 Dec 2026 11:59:00 GMT", WALL_TIME), 0);
    EXPECT_FALSE(retryAfterMs("soon", WALL_TIME));
    EXPECT_FALSE(retryAfterMs("-5", WALL_TIME));
    EXPECT_EQ(retryAfterMs("999999999999999999999", WALL_TIME),
              std::numeric_limits<qint64>::max());
}

TEST(PotatQueue, AChannelThrottlePausesCatalogAndPendingLookups)
{
    RequestQueue queue;
    queue.enqueue({QStringLiteral("fixture_first"), true}, 0);
    queue.enqueue({{}, true}, 1);
    ASSERT_EQ(queue.take(250).size(), 1U);
    EXPECT_TRUE(queue.throttle(429, "60", 300, WALL_TIME));
    queue.finish();

    queue.enqueue({QStringLiteral("fixture_next"), true}, 500);
    EXPECT_EQ(queue.waitMs(500), 59800);
    EXPECT_TRUE(queue.take(60299).empty());
    const auto catalog = queue.take(60300);
    ASSERT_EQ(catalog.size(), 1U);
    EXPECT_TRUE(catalog.front().login.isEmpty());

    EXPECT_TRUE(queue.throttle(503, "120", 60400, WALL_TIME));
    queue.finish();
    EXPECT_TRUE(queue.take(180399).empty());
    ASSERT_EQ(queue.take(180400).size(), 1U);
    queue.finish();
}

TEST(PotatQueue, CapsFallbackDelayWithoutShorteningServerDelay)
{
    RequestQueue queue;
    queue.enqueue({{}, true}, 0);
    EXPECT_FALSE(queue.throttle(500, "999", 0, WALL_TIME));
    qint64 now = 0;
    for (const qint64 delay :
         {30000, 60000, 120000, 240000, 480000, 600000, 600000})
    {
        EXPECT_TRUE(queue.throttle(503, {}, now, WALL_TIME));
        EXPECT_EQ(queue.waitMs(now), delay);
        now += delay;
    }

    EXPECT_TRUE(queue.throttle(429, "7200", now, WALL_TIME));
    EXPECT_EQ(queue.waitMs(now), 7200000);
    queue.noteSuccess();
    EXPECT_EQ(queue.waitMs(now), 7200000);
    now += 7200000;
    EXPECT_TRUE(queue.throttle(429, "invalid", now, WALL_TIME));
    EXPECT_EQ(queue.waitMs(now), 30000);
}

TEST(PotatQueue, AnOverflowingHeaderCannotReleaseTheQueueEarly)
{
    RequestQueue queue;
    queue.enqueue({{}, true}, 0);
    EXPECT_TRUE(queue.throttle(429, "999999999999999999999", 200, WALL_TIME));
    EXPECT_EQ(queue.waitMs(200), std::numeric_limits<qint64>::max() - 200);
    EXPECT_TRUE(queue.take(600000).empty());
}

TEST(PotatChannelResponse, MapsJoinedAndPartedWhileIsolatingUnresolvedEntries)
{
    const QByteArray json = R"({
        "statusCode": 200,
        "data": [
            {"user":{"username":"FIXTURE_JOINED","platform":"twitch"},
             "channel":{"state":"JOINED","settings":{"prefix":["!","#"]}}},
            {"user":{"username":"fixture_joined","platform":"kick"},
             "channel":{"isChannel":false}},
            {"user":{"username":"fixture_parted"},"channel":{"isChannel":false}},
            {"user":{"username":"fixture_duplicate"},"channel":{"isChannel":true}},
            {"user":{"username":"FIXTURE_DUPLICATE"},"channel":{"isChannel":false}},
            {"user":{"username":"fixture_bad"},"channel":{"isChannel":"yes"}},
            {"user":{"username":"fixture_bad_prefix"},
             "channel":{"isChannel":true,"prefix":{}}},
            {"user":{"username":"fixture_bad_settings"},
             "channel":{"state":"JOINED","settings":{"prefix":[7]}}},
            {"user":{"username":"fixture_bad_commands"},
             "channel":{"state":"JOINED","commands":{}}},
            {"user":{"username":"fixture_bad_mixed"},
             "channel":{"state":"JOINED","isChannel":"yes"}},
            {"user":{"username":"fixture_unknown"},"channel":null},
            {"channel":{"isChannel":true}},
            {"user":{"username":"fixture_unrequested"},"channel":{"isChannel":true}}
        ]
    })";
    const QStringList requested{
        QStringLiteral("fixture_parted"), QStringLiteral("fixture_joined"),
        QStringLiteral("fixture_duplicate"), QStringLiteral("fixture_bad"),
        QStringLiteral("fixture_unknown"), QStringLiteral("fixture_missing"),
        QStringLiteral("fixture_bad_prefix"),
        QStringLiteral("fixture_bad_settings"),
        QStringLiteral("fixture_bad_commands"),
        QStringLiteral("fixture_bad_mixed"),
    };
    const auto records = parseChannelResponse(json, requested);
    ASSERT_EQ(records.size(), 2);
    const auto joined = records.constFind(QStringLiteral("fixture_joined"));
    const auto parted = records.constFind(QStringLiteral("fixture_parted"));
    ASSERT_NE(joined, records.cend());
    ASSERT_NE(parted, records.cend());
    EXPECT_TRUE(joined->record.joined);
    EXPECT_EQ(joined->record.prefixes,
              (QStringList{QStringLiteral("!"), QStringLiteral("#")}));
    EXPECT_FALSE(parted->record.joined);
    EXPECT_FALSE(joined->hasOriginalPayload);
    EXPECT_FALSE(parted->hasOriginalPayload);
    EXPECT_FALSE(joined->payload.contains("fixture_parted"));
    const auto cachedJoined = parseChannel(joined->payload);
    const auto cachedParted = parseChannel(parted->payload);
    ASSERT_TRUE(cachedJoined);
    ASSERT_TRUE(cachedParted);
    EXPECT_TRUE(cachedJoined->joined);
    EXPECT_FALSE(cachedParted->joined);
}

TEST(PotatChannelResponse, PreservesExactBytesOnlyForSingleLoginRepresentation)
{
    const auto login = QStringLiteral("fixture_user");
    const QByteArray json = R"({
        "data":[{"user":{"username":"fixture_user"},
                 "channel":{"isChannel":true,"prefix":"!"}}]
    })";
    const auto single = parseChannelResponse(json, {login});
    ASSERT_EQ(single.size(), 1);
    EXPECT_TRUE(single[login].hasOriginalPayload);
    EXPECT_EQ(single[login].payload, json);
    EXPECT_EQ(single[login].record.prefixes, QStringList{QStringLiteral("!")});

    const auto split = parseChannelResponse(
        json, {login, QStringLiteral("fixture_missing")});
    ASSERT_EQ(split.size(), 1);
    EXPECT_FALSE(split[login].hasOriginalPayload);
    EXPECT_NE(split[login].payload, json);
    EXPECT_FALSE(parseChannelResponse("not JSON", {login}).contains(login));
    EXPECT_FALSE(parseChannelResponse(R"({"data":[]})", {login}).contains(login));
    EXPECT_FALSE(parseChannelResponse(
        R"({"statusCode":404,"data":[{"user":{"username":"fixture_user"},
            "channel":{"isChannel":true}}]})", {login}).contains(login));
}

TEST(PotatChannelValidator, RequiresTheSameLoginAndPayload)
{
    const auto login = QStringLiteral("fixture_one");
    const auto etag = QStringLiteral("W/\"example\"");
    const QByteArray cached = R"({"data":[{"join_status":"JOINED"}]})";
    const QByteArray replacement = R"({"data":[{"join_status":"PARTED"}]})";
    const auto metadata = channelMetadata(login, etag, cached);

    EXPECT_EQ(channelValidator(metadata, login, cached), etag);
    EXPECT_TRUE(channelValidator(metadata, login, replacement).isEmpty());
    EXPECT_TRUE(channelValidator(metadata, login, {}).isEmpty());
    EXPECT_TRUE(
        channelValidator(metadata, QStringLiteral("fixture_two"), cached)
            .isEmpty());

    const QJsonObject legacy{{QStringLiteral("login"), login},
                             {QStringLiteral("etag"), etag}};
    EXPECT_TRUE(channelValidator(legacy, login, cached).isEmpty());
}

}  // namespace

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
    queue.enqueue(login, true, 0);
    queue.enqueue(login, false, 80);
    queue.enqueue(login, true, 160);
    queue.enqueue(QStringLiteral("fixture_two"), true, 200);
    EXPECT_EQ(queue.waitMs(249), 1);
    EXPECT_FALSE(queue.take(249));

    const auto request = queue.take(250);
    ASSERT_TRUE(request);
    EXPECT_EQ(request->login, login);
    EXPECT_FALSE(request->useEtag);
    EXPECT_FALSE(queue.contains(login));
    EXPECT_FALSE(queue.take(1500));
    queue.finish();

    const auto second = queue.take(1500);
    ASSERT_TRUE(second);
    EXPECT_EQ(second->login, QStringLiteral("fixture_two"));
    queue.finish();
    EXPECT_FALSE(queue.waitMs(1500));
}

TEST(PotatQueue, PacesCatalogAndManyDistinctLookups)
{
    RequestQueue queue;
    queue.enqueue({}, true, 0);
    for (int i = 0; i < 100; ++i)
    {
        queue.enqueue(QStringLiteral("fixture_") + QString::number(i), true, 0);
    }

    int starts = 0;
    qint64 now = 250;
    while (now < 60250)
    {
        const auto request = queue.take(now);
        ASSERT_TRUE(request);
        if (starts == 0)
        {
            EXPECT_TRUE(request->login.isEmpty());
        }
        queue.finish();
        ++starts;
        const auto wait = queue.waitMs(now);
        ASSERT_TRUE(wait);
        EXPECT_EQ(*wait, 1250);
        EXPECT_FALSE(queue.take(now + *wait - 1));
        now += *wait;
    }
    EXPECT_EQ(starts, 48);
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
    queue.enqueue(QStringLiteral("fixture_first"), true, 0);
    queue.enqueue({}, true, 1);
    ASSERT_TRUE(queue.take(250));
    EXPECT_TRUE(queue.throttle(429, "60", 300, WALL_TIME));
    queue.finish();

    queue.enqueue(QStringLiteral("fixture_next"), true, 500);
    EXPECT_EQ(queue.waitMs(500), 59800);
    EXPECT_FALSE(queue.take(60299));
    const auto catalog = queue.take(60300);
    ASSERT_TRUE(catalog);
    EXPECT_TRUE(catalog->login.isEmpty());

    EXPECT_TRUE(queue.throttle(503, "120", 60400, WALL_TIME));
    queue.finish();
    EXPECT_FALSE(queue.take(180399));
    ASSERT_TRUE(queue.take(180400));
    queue.finish();
}

TEST(PotatQueue, CapsFallbackDelayWithoutShorteningServerDelay)
{
    RequestQueue queue;
    queue.enqueue({}, true, 0);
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
    queue.enqueue({}, true, 0);
    EXPECT_TRUE(queue.throttle(429, "999999999999999999999", 200, WALL_TIME));
    EXPECT_EQ(queue.waitMs(200), std::numeric_limits<qint64>::max() - 200);
    EXPECT_FALSE(queue.take(600000));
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

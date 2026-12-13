// SPDX-License-Identifier: MIT

#include "providers/cyextv/CyexTvLookup.hpp"

#include "messages/Emote.hpp"
#include "Test.hpp"

using namespace chatterino;

namespace {

constexpr auto CATALOG = R"json({
    "badges": [
        {"id":"a","name":"Example","extra":true,
         "image":{"kind":"badge","ready":true,"animated":true,"files":[
            {"width":18,"height":18,"is_static":true,"format":"webp","mime":"image/webp",
             "url":"https://cdn.cyex.tv/cosmetics/badges/example/1x_static.webp"},
            {"width":18,"height":18,"is_static":false,"format":"webp","mime":"image/webp",
             "url":"https://cdn.cyex.tv/cosmetics/badges/example/1x.webp"},
            {"width":36,"height":36,"is_static":false,"format":"webp","mime":"image/webp",
             "url":"https://outside.invalid/cosmetics/badges/example/2x.webp"},
            {"width":72,"height":72,"is_static":false,"format":"webp","mime":"image/webp",
             "url":"https://cdn.cyex.tv/cosmetics/badges/example/4x.webp"},
            {"width":72,"height":72,"is_static":true,"format":"webp","mime":"image/webp",
             "url":"https://cdn.cyex.tv/cosmetics/badges/example/4x_static.webp"}
         ]}},
        {"id":"bad","image":{}}, {"name":"Missing"}, {},
        {"id":"empty","name":"Empty","image":{"kind":"badge","ready":true,"files":[]}}
    ]
})json";

}  // namespace

TEST(CyexTvBadges, SelectsSizedWebPAndRejectsUnsafeOrMissingArt)
{
    const auto catalog = cyextv::parseCatalog(CATALOG);
    ASSERT_TRUE(catalog);
    ASSERT_EQ(catalog->size(), 1);
    const auto badge = catalog->value("a");
    EXPECT_EQ(badge.name, "Example");
    EXPECT_TRUE(badge.urls[0].endsWith("/1x.webp"));
    EXPECT_TRUE(badge.urls[1].isEmpty());
    EXPECT_TRUE(badge.urls[2].endsWith("/4x.webp"));
    EXPECT_FALSE(cyextv::parseCatalog("{}"));
    EXPECT_FALSE(cyextv::parseCatalog("invalid"));
    EXPECT_TRUE(cyextv::parseCatalog(R"({"badges":[]})")->empty());
}

TEST(CyexTvBadges, IgnoresPaintOnlyMissingAndUnknownBadgeIds)
{
    const auto catalog = cyextv::parseCatalog(CATALOG);
    ASSERT_TRUE(catalog);
    const auto users = cyextv::parseUsers(R"json({"users":[
        {"platform_user_id":"1","badge_id":"a","unknown":false},
        {"platform_user_id":"2","badge_id":"absent"},
        {"platform_user_id":"3","paint_id":"a"},
        {"platform_user_id":"4","badge_id":null},
        {"badge_id":"a"}, {}, {"platform_user_id":false,"badge_id":"a"}
    ]})json", *catalog);
    ASSERT_TRUE(users);
    ASSERT_EQ(users->size(), 1);
    EXPECT_EQ(users->value("1"), "a");
    EXPECT_TRUE(cyextv::parseUsers(R"({"users":[]})", *catalog)->empty());
    EXPECT_FALSE(cyextv::parseUsers(R"({"users":{}})", *catalog));
    EXPECT_FALSE(cyextv::parseUsers("{}", *catalog));
}

TEST(CyexTvBadges, CoalescesAndSplitsWithInFlightDeduplication)
{
    cyextv::LookupQueue queue;
    queue.catalogLoaded(0);
    EXPECT_FALSE(queue.lookup("invalid", 0).wake);
    const auto first = queue.lookup("1", 0);
    EXPECT_TRUE(first.wake);
    EXPECT_EQ(queue.lookup("1", 180).pending, first.pending);
    for (int i = 2; i <= 201; ++i)
    {
        EXPECT_FALSE(queue.lookup(QString::number(i), 200).wake);
    }
    EXPECT_GT(queue.waitMs(249), 0);
    EXPECT_EQ(queue.waitMs(250), 0);
    auto batch = queue.start(250).ids;
    ASSERT_EQ(batch.size(), 100);
    EXPECT_EQ(queue.lookup("1", 300).pending, first.pending);
    EXPECT_GT(queue.waitMs(749), 0);
    EXPECT_EQ(queue.waitMs(750), 0);
    EXPECT_EQ(queue.start(750).ids.size(), 100);
    EXPECT_EQ(queue.start(1250).ids.size(), 1);
}

TEST(CyexTvBadges, ExpiresBothSuccessfulAndNegativeLookups)
{
    cyextv::LookupQueue queue;
    queue.catalogLoaded(0);
    const auto one = queue.lookup("1", 0);
    queue.lookup("2", 0);
    ASSERT_EQ(queue.start(250).ids.size(), 2);
    const auto badge = std::make_shared<Emote>();
    EXPECT_EQ(queue.resolve("1", badge, 500), one.pending);
    queue.resolve("2", {}, 500);
    EXPECT_EQ(queue.lookup("1", 300500).badge, badge);
    const auto absent = queue.lookup("2", 300499);
    EXPECT_FALSE(absent.pending);
    EXPECT_FALSE(absent.badge);
    EXPECT_TRUE(queue.lookup("2", 300500).pending);
    EXPECT_TRUE(queue.lookup("1", 600500).pending);
}

TEST(CyexTvBadges, RetryAfterPausesBothRoutesAndSurvivesDisable)
{
    cyextv::LookupQueue queue;
    EXPECT_TRUE(queue.catalogDue(0));
    EXPECT_TRUE(queue.start(0).kind == cyextv::Request::Kind::Catalog);
    queue.failed({}, 429, "60", 100);
    queue.lookup("1", 200);
    EXPECT_EQ(queue.waitMs(60000), 100);
    ASSERT_TRUE(queue.start(60100).kind == cyextv::Request::Kind::Catalog);
    queue.catalogLoaded(60101);
    EXPECT_EQ(queue.waitMs(60101), 499);
    const auto batch = queue.start(60600).ids;
    ASSERT_EQ(batch.size(), 1);
    queue.failed(batch, 429, "2000", 61000);
    EXPECT_GT(queue.waitMs(1900000), 0);
    queue.clearUsers();
    EXPECT_GT(queue.waitMs(2060999), 0);
    EXPECT_EQ(queue.waitMs(2061000), 0);
    EXPECT_TRUE(queue.catalogDue(2061000));
}

TEST(CyexTvBadges, LaterLookupResolvesRowsAfterExhaustedRetries)
{
    cyextv::LookupQueue queue;
    queue.catalogLoaded(0);
    const auto first = queue.lookup("1", 0);
    auto now = qint64{250};
    for (int n = 0; n < 3; ++n)
    {
        const auto request = queue.start(now);
        ASSERT_EQ(request.kind, cyextv::Request::Kind::Users);
        ASSERT_EQ(request.ids.size(), 1);
        queue.failed(request.ids, 503, "10", now);
        now += 20000;
    }
    const auto next = queue.lookup("1", now);
    EXPECT_TRUE(next.wake);
    EXPECT_EQ(next.pending, first.pending);
    ASSERT_EQ(queue.start(now + 250).ids.size(), 1);
    const auto badge = std::make_shared<Emote>();
    EXPECT_EQ(queue.resolve("1", badge, now + 500), first.pending);
    EXPECT_EQ(queue.lookup("1", now + 600).badge, badge);
}

TEST(CyexTvBadges, CapsOutstandingIdsAndRetries)
{
    cyextv::LookupQueue queue;
    queue.catalogLoaded(0);
    for (int i = 1; i <= 5000; ++i)
    {
        ASSERT_TRUE(queue.lookup(QString::number(i), 0).pending);
    }
    EXPECT_FALSE(queue.lookup("5001", 0).pending);
    auto now = qint64{250};
    for (int n = 0; n < 3; ++n)
    {
        auto batch = queue.start(now).ids;
        ASSERT_EQ(batch.size(), 100);
        EXPECT_EQ(batch.front(), "1");
        queue.failed(batch, 429, "invalid", now);
        ASSERT_GT(queue.waitMs(now), 0);
        now += queue.waitMs(now);
    }
    EXPECT_TRUE(queue.lookup("5001", now).pending);
    EXPECT_EQ(queue.start(now).ids.front(), "101");
}

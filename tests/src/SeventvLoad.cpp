// SPDX-License-Identifier: MIT

#include "providers/seventv/SeventvLoad.hpp"

#include "Test.hpp"

using namespace chatterino::seventv;

TEST(SeventvLoad, FocusSpacingAndCapacity)
{
    ChannelQueue queue;
    auto owner = std::make_shared<int>();
    int calls = 0;
    bool focused = false;
    for (int i = 0; i < 50; ++i)
    {
        queue.jobs.push_back({{}, [&] { ++calls; }});
    }
    queue.jobs.push_back({owner, [&] { focused = true; }});
    queue.startOne(0, owner.get());
    EXPECT_TRUE(focused);
    EXPECT_FALSE(queue.ready(49));
    for (int i = 1; i < 6; ++i)
    {
        ASSERT_TRUE(queue.ready(i * 50));
        queue.startOne(i * 50, nullptr);
    }
    EXPECT_EQ(calls, 5);
    EXPECT_FALSE(queue.ready(30000));
    queue.finish(true);
    EXPECT_TRUE(queue.ready(30000));
    EXPECT_EQ(queue.peak, 6);
    EXPECT_EQ(queue.timeouts, 1);
}

TEST(SeventvLoad, BoundedRecovery)
{
    EXPECT_EQ(retryDelay(1, 0), 2000);
    EXPECT_EQ(retryDelay(2, 500), 4500);
    EXPECT_TRUE(retryCosmetic(1, 0));
    EXPECT_TRUE(retryCosmetic(2, 502));
    EXPECT_FALSE(retryCosmetic(3, 502));
    EXPECT_FALSE(retryCosmetic(1, 404));
    EXPECT_FALSE(retryCosmetic(1, 429));
    EXPECT_FALSE(retryCosmetic(1, 503));
}

TEST(SeventvLoad, LateDefinitionAndDuplicateGrant)
{
    PendingAssignments<int> pending;
    const auto id = QStringLiteral("A");
    pending.record(1, id, false, 0);
    pending.record(1, id, false, 5000);
    EXPECT_EQ(pending.overdue(9999), 0);
    EXPECT_EQ(pending.overdue(10000), 1);
    int applied = 0;
    pending.resolve(id, [&](int key) { applied += key; });
    pending.resolve(id, [&](int) { FAIL(); });
    EXPECT_EQ(applied, 1);
    EXPECT_EQ(pending.overdue(20000), 0);
}

TEST(SeventvLoad, RevokedAndSupersededGrants)
{
    PendingAssignments<int> pending;
    const auto a = QStringLiteral("A");
    const auto b = QStringLiteral("B");
    pending.record(1, a, false, 0);
    pending.cancel(1, a);
    pending.record(2, a, false, 0);
    pending.record(2, b, true, 1);
    pending.record(3, a, false, 0);
    pending.record(3, b, false, 1);
    pending.cancel(3, a);
    pending.resolve(a, [&](int) { FAIL(); });
    EXPECT_EQ(pending.overdue(20000), 1);
    pending.resolve(b, [&](int key) { EXPECT_EQ(key, 3); });
    EXPECT_EQ(pending.overdue(20000), 0);
}

TEST(SeventvLoad, OnlyNewlyResolvedRowsNeedLayout)
{
    unsigned seen = 0;
    int calls = 0;
    auto lookup = [&] { return ++calls == 2; };
    EXPECT_FALSE(resolveLateBadge(seen, 1, lookup));
    EXPECT_FALSE(resolveLateBadge(seen, 1, lookup));
    EXPECT_TRUE(resolveLateBadge(seen, 2, lookup));
    EXPECT_FALSE(resolveLateBadge(seen, 2, lookup));
    EXPECT_EQ(calls, 2);
}

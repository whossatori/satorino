// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/MessagePacer.hpp"

#include "Test.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <functional>

using namespace chatterino::satorino;
using namespace std::chrono_literals;

namespace {

constexpr auto FRAME = 16ms;
constexpr auto MAX_DELAY = 3000ms;

struct Result {
    size_t shown = 0;
    size_t left = 0;
    /// Most messages that were shown in one frame
    size_t mostAtOnce = 0;
    std::chrono::milliseconds longestWait{0};
    /// Longest time in which nothing was shown
    std::chrono::milliseconds longestPause{0};
};

/// Runs the pacer like a ChannelView does.
///
/// @param arriving How many messages arrive in the frame at that time
/// @param measureFrom The results only contain what happened after this
Result run(std::chrono::milliseconds duration,
           const std::function<size_t(std::chrono::milliseconds)> &arriving,
           std::chrono::milliseconds measureFrom = 0ms)
{
    MessagePacer pacer;
    std::deque<std::chrono::milliseconds> waiting;
    Result result;
    auto lastShown = measureFrom;

    for (auto now = 0ms; now < duration; now += FRAME)
    {
        const MessagePacer::TimePoint time{now};
        for (auto i = arriving(now); i > 0; --i)
        {
            pacer.arrived(time);
            waiting.push_back(now);
        }
        if (waiting.empty())
        {
            pacer.rest();
            continue;
        }

        const auto count = pacer.take(
            time, waiting.size(), MessagePacer::TimePoint{waiting.front()},
            MAX_DELAY);
        EXPECT_LE(count, waiting.size());
        if (count > 0 && now >= measureFrom)
        {
            result.shown += count;
            result.mostAtOnce = std::max(result.mostAtOnce, count);
            result.longestWait =
                std::max(result.longestWait, now - waiting.front());
            result.longestPause =
                std::max(result.longestPause, now - lastShown);
            lastShown = now;
        }
        waiting.erase(waiting.begin(),
                      waiting.begin() + static_cast<std::ptrdiff_t>(count));
    }

    result.left = waiting.size();
    return result;
}

}  // namespace

TEST(MessagePacer, ShowsSingleMessagesRightAway)
{
    const auto result = run(10s, [](auto now) {
        return now % 1600ms == 0ms ? 1 : 0;
    });

    EXPECT_EQ(result.shown, 7);
    EXPECT_EQ(result.left, 0);
    EXPECT_EQ(result.longestWait, 0ms);
}

TEST(MessagePacer, SpreadsBursts)
{
    // 30 messages per second on average
    const auto result = run(
        60s,
        [](auto now) {
            return now % 2400ms == 0ms ? 72 : 0;
        },
        12s);

    EXPECT_LE(result.mostAtOnce, 3);
    EXPECT_LE(result.longestPause, 300ms);
    EXPECT_LE(result.longestWait, MAX_DELAY);
}

TEST(MessagePacer, KeepsUpWithFastChats)
{
    // 625 messages per second
    const auto result = run(20s, [](auto) {
        return 10;
    });

    EXPECT_LE(result.longestWait, MAX_DELAY);
    EXPECT_LE(result.left, 2000);
}

TEST(MessagePacer, NothingWaitsTooLong)
{
    // A huge burst in a quiet chat
    const auto result = run(5s, [](auto now) {
        return now == 0ms ? 5000 : 0;
    });

    EXPECT_EQ(result.shown, 5000);
    EXPECT_EQ(result.left, 0);
    EXPECT_LE(result.longestWait, MAX_DELAY + FRAME);
}

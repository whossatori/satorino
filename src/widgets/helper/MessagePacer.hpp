// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <chrono>
#include <cstddef>
#include <deque>

namespace chatterino::satorino {

/// Decides when to show messages, so that bursts of them become a steady flow.
///
/// Twitch delivers some fast chats in bursts, with seconds of silence between
/// them. This shows messages at the average speed of the chat instead. No
/// message waits longer than the maximum delay, and a few messages that arrive
/// together are shown almost immediately.
class MessagePacer
{
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    /// Has to be called for every new message.
    void arrived(TimePoint now);

    /// Returns how many of the waiting messages should be shown now.
    ///
    /// @param waiting How many messages are waiting, including new ones
    /// @param oldest When the first one of them arrived
    /// @param maxDelay How long a message may wait
    size_t take(TimePoint now, size_t waiting, TimePoint oldest,
                std::chrono::milliseconds maxDelay);

    /// Nothing is waiting anymore, so the next message is shown right away.
    void rest();

private:
    /// Average speed of the chat in messages per second
    double averageRate(TimePoint now);

    /// When the messages of the last few seconds arrived
    std::deque<TimePoint> arrivals_;
    TimePoint measuringSince_;
    TimePoint lastTake_;
    /// Fraction of a message that's left from the last call
    double credit_ = 1;
    bool resting_ = true;
};

}  // namespace chatterino::satorino

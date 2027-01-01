// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/MessagePacer.hpp"

#include <algorithm>

namespace chatterino::satorino {

namespace {

using Seconds = std::chrono::duration<double>;

/// The average speed is measured over this time
constexpr std::chrono::seconds WINDOW{10};
/// Messages per second. Small groups of messages aren't held back for long.
constexpr double MIN_RATE = 12;
/// A bit faster than messages arrive, so the waiting ones get fewer
constexpr double CATCH_UP = 1.05;
/// One frame. The last messages before the deadline are shown together.
constexpr double MIN_TIME_LEFT = 0.016;

}  // namespace

void MessagePacer::arrived(TimePoint now)
{
    while (!this->arrivals_.empty() && this->arrivals_.front() < now - WINDOW)
    {
        this->arrivals_.pop_front();
    }
    if (this->arrivals_.empty())
    {
        this->measuringSince_ = now;
    }
    this->arrivals_.push_back(now);
}

size_t MessagePacer::take(TimePoint now, size_t waiting, TimePoint oldest,
                          std::chrono::milliseconds maxDelay)
{
    if (waiting == 0)
    {
        this->rest();
        return 0;
    }

    const auto elapsed =
        this->resting_ ? 0.0 : Seconds(now - this->lastTake_).count();
    this->resting_ = false;
    this->lastTake_ = now;

    const auto count = static_cast<double>(waiting);
    const auto timeLeft =
        std::max(MIN_TIME_LEFT, Seconds(maxDelay - (now - oldest)).count());
    const auto rate = std::max(
        {MIN_RATE, this->averageRate(now) * CATCH_UP, count / timeLeft});

    this->credit_ += rate * elapsed;
    if (this->credit_ >= count)
    {
        this->credit_ = 0;
        return waiting;
    }

    const auto taken = static_cast<size_t>(this->credit_);
    this->credit_ -= static_cast<double>(taken);
    return taken;
}

void MessagePacer::rest()
{
    this->credit_ = 1;
    this->resting_ = true;
}

double MessagePacer::averageRate(TimePoint now)
{
    while (!this->arrivals_.empty() && this->arrivals_.front() < now - WINDOW)
    {
        this->arrivals_.pop_front();
    }

    const auto measured = std::clamp(
        Seconds(now - this->measuringSince_).count(), 1.0,
        Seconds(WINDOW).count());
    return static_cast<double>(this->arrivals_.size()) / measured;
}

}  // namespace chatterino::satorino

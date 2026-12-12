// SPDX-License-Identifier: MIT

#include "providers/potat/PotatRequestQueue.hpp"

#include <QByteArray>

#include <algorithm>
#include <cassert>
#include <limits>
#include <utility>

namespace chatterino::potat::detail {
namespace {

constexpr qint64 COALESCE_MS = 250;
// Keep the existing client pacing while the API's rate accounting is unspecified.
constexpr qint64 REQUEST_SPACING_MS = 1250;
constexpr qint64 MAX_BACKOFF_MS = 600000;

qint64 deadline(qint64 now, qint64 delay)
{
    return now + std::min(delay, std::numeric_limits<qint64>::max() - now);
}

}  // namespace

std::optional<qint64> retryAfterMs(const QByteArray &header,
                                   const QDateTime &utcNow)
{
    const auto value = header.trimmed();
    if (value.isEmpty())
    {
        return std::nullopt;
    }
    if (std::ranges::all_of(value, [](char c) {
            return c >= '0' && c <= '9';
        }))
    {
        constexpr auto max = std::numeric_limits<qint64>::max();
        bool valid = false;
        const auto seconds = value.toLongLong(&valid);
        return !valid || seconds > max / 1000 ? max : seconds * 1000;
    }

    auto date = QString::fromLatin1(value);
    if (date.endsWith(QStringLiteral(" GMT")))
    {
        date.chop(3);
        date += QStringLiteral("+0000");
    }
    const auto time = QDateTime::fromString(date, Qt::RFC2822Date);
    if (!time.isValid())
    {
        return std::nullopt;
    }
    return std::max(qint64{0}, utcNow.msecsTo(time));
}

void RequestQueue::enqueue(Lookup lookup, qint64 now)
{
    const auto it = this->pending_.find(lookup.login);
    if (it != this->pending_.end())
    {
        // A pending unconditional validation must stay unconditional.
        it->useEtag = it->useEtag && lookup.useEtag;
        it->allowBatch = it->allowBatch && lookup.allowBatch;
        return;
    }
    if (this->order_.empty())
    {
        this->coalescedAt_ = deadline(now, COALESCE_MS);
    }
    this->order_.push_back(lookup.login);
    this->pending_.insert(this->order_.back(), std::move(lookup));
}

bool RequestQueue::contains(const QString &login) const
{
    return this->pending_.contains(login);
}

std::optional<qint64> RequestQueue::waitMs(qint64 now) const
{
    if (this->order_.empty() || this->inFlight_)
    {
        return std::nullopt;
    }
    const auto ready =
        std::max({this->coalescedAt_, this->nextStart_, this->pausedUntil_});
    return std::max(qint64{0}, ready - now);
}

std::vector<Lookup> RequestQueue::take(qint64 now)
{
    if (this->waitMs(now) != 0)
    {
        return {};
    }

    std::vector<Lookup> lookups;
    do
    {
        lookups.push_back(this->pending_.take(this->order_.front()));
        this->order_.pop_front();
    } while (!lookups.front().login.isEmpty() && lookups.front().allowBatch &&
             lookups.size() < MAX_USERS_PER_REQUEST && !this->order_.empty() &&
             !this->order_.front().isEmpty() &&
             this->pending_.constFind(this->order_.front())->allowBatch);

    this->inFlight_ = true;
    this->nextStart_ = deadline(now, REQUEST_SPACING_MS);
    return lookups;
}

void RequestQueue::finish()
{
    assert(this->inFlight_);
    this->inFlight_ = false;
}

bool RequestQueue::throttle(int status, const QByteArray &retryAfter,
                            qint64 now, const QDateTime &utcNow)
{
    if (status != 429 && status != 503)
    {
        return false;
    }

    const auto serverDelay = retryAfterMs(retryAfter, utcNow).value_or(0);
    const auto clientDelay =
        std::min(qint64(this->backoff_.next().count()), MAX_BACKOFF_MS);
    const auto delay = std::max(serverDelay, clientDelay);
    this->pausedUntil_ = std::max(this->pausedUntil_, deadline(now, delay));
    return true;
}

void RequestQueue::noteSuccess()
{
    this->backoff_.reset();
}

}  // namespace chatterino::potat::detail

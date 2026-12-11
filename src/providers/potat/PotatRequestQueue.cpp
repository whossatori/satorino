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
// The public /help response reported X-RateLimit-Limit: 60. Leave
// headroom while using single-user requests until the batch API is confirmed.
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

void RequestQueue::enqueue(const QString &login, bool useEtag, qint64 now)
{
    const auto it = this->pending_.find(login);
    if (it != this->pending_.end())
    {
        // A pending unconditional validation must stay unconditional.
        *it = *it && useEtag;
        return;
    }
    if (this->order_.empty())
    {
        this->coalescedAt_ = deadline(now, COALESCE_MS);
    }
    this->pending_.insert(login, useEtag);
    this->order_.push_back(login);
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

std::optional<Lookup> RequestQueue::take(qint64 now)
{
    if (this->waitMs(now) != 0)
    {
        return std::nullopt;
    }
    auto login = this->order_.front();
    this->order_.pop_front();
    const auto useEtag = this->pending_.take(login);
    this->inFlight_ = true;
    this->nextStart_ = deadline(now, REQUEST_SPACING_MS);
    return Lookup{std::move(login), useEtag};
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

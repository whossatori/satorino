// SPDX-License-Identifier: MIT

#pragma once

#include "util/ExponentialBackoff.hpp"

#include <QDateTime>
#include <QHash>
#include <QString>

#include <cstddef>
#include <deque>
#include <optional>
#include <vector>

namespace chatterino::potat::detail {

// The published endpoint supports lists but gives no maximum.
inline constexpr std::size_t MAX_USERS_PER_REQUEST = 16;

struct Lookup {
    QString login;  // Empty for the shared command catalog.
    bool useEtag = true;
    bool allowBatch = true;
};

std::optional<qint64> retryAfterMs(const QByteArray &header,
                                   const QDateTime &utcNow);

class RequestQueue
{
public:
    void enqueue(Lookup lookup, qint64 now);
    bool contains(const QString &login) const;
    std::optional<qint64> waitMs(qint64 now) const;
    std::vector<Lookup> take(qint64 now);
    void finish();

    // Returns true for responses requiring a host-wide pause.
    bool throttle(int status, const QByteArray &retryAfter, qint64 now,
                  const QDateTime &utcNow);
    void noteSuccess();

private:
    std::deque<QString> order_;
    QHash<QString, Lookup> pending_;
    qint64 coalescedAt_ = 0;
    qint64 nextStart_ = 0;
    qint64 pausedUntil_ = 0;
    ExponentialBackoff<6> backoff_{std::chrono::seconds(30)};
    bool inFlight_ = false;
};

}  // namespace chatterino::potat::detail

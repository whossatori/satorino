// SPDX-License-Identifier: MIT

#pragma once

#include "util/ExponentialBackoff.hpp"

#include <QDateTime>
#include <QHash>
#include <QString>

#include <deque>
#include <optional>

namespace chatterino::potat::detail {

struct Lookup {
    QString login;  // Empty for the shared command catalog.
    bool useEtag = true;
};

std::optional<qint64> retryAfterMs(const QByteArray &header,
                                   const QDateTime &utcNow);

class RequestQueue
{
public:
    void enqueue(const QString &login, bool useEtag, qint64 now);
    bool contains(const QString &login) const;
    std::optional<qint64> waitMs(qint64 now) const;
    std::optional<Lookup> take(qint64 now);
    void finish();

    // Returns true for responses requiring a host-wide pause.
    bool throttle(int status, const QByteArray &retryAfter, qint64 now,
                  const QDateTime &utcNow);
    void noteSuccess();

private:
    std::deque<QString> order_;
    QHash<QString, bool> pending_;
    qint64 coalescedAt_ = 0;
    qint64 nextStart_ = 0;
    qint64 pausedUntil_ = 0;
    ExponentialBackoff<6> backoff_{std::chrono::seconds(30)};
    bool inFlight_ = false;
};

}  // namespace chatterino::potat::detail

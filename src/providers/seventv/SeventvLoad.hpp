// SPDX-License-Identifier: MIT
#pragma once

#include <QHash>
#include <QString>

#include <algorithm>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <utility>

namespace chatterino::seventv {

// satorino: only channel metadata competes for these slots. No chatter
// lookups, websocket subscriptions, account requests or images here.
struct ChannelQueue {
    struct Job {
        std::weak_ptr<void> owner;
        std::function<void()> start;
    };
    static constexpr int LIMIT = 6;
    static constexpr int SPACING = 50;
    std::deque<Job> jobs;
    int active = 0;
    int peak = 0;
    int timeouts = 0;
    int retries = 0;
    qint64 next = 0;

    bool ready(qint64 now) const
    {
        return !jobs.empty() && active < LIMIT && now >= next;
    }

    void startOne(qint64 now, const void *focused)
    {
        auto it = jobs.begin();
        if (focused)
        {
            const auto match = std::find_if(it, jobs.end(), [focused](const Job &job) {
                return job.owner.lock().get() == focused;
            });
            if (match != jobs.end())
            {
                it = match;
            }
        }
        auto start = std::move(it->start);
        jobs.erase(it);
        next = now + SPACING;
        peak = std::max(peak, ++active);
        start();
    }

    void finish(bool timedOut)
    {
        --active;
        timeouts += timedOut;
    }
};

inline int retryDelay(int attempt, int jitter)
{
    return (attempt == 1 ? 2000 : 4000) + jitter;
}

// Only a newly found badge changes row geometry. A miss can be
// reconsidered when a later burst of assignments is published.
template <class Lookup>
bool resolveLateBadge(unsigned &seen, unsigned revision, Lookup lookup)
{
    if (seen == revision)
    {
        return false;
    }
    seen = revision;
    return lookup();
}

inline bool retryCosmetic(int attempt, int status)
{
    return attempt < 3 && (status == 0 || status == 408 || status == 500 ||
                           status == 502 || status == 504);
}

// Definitions and grants can arrive over different sockets. Keep only
// the latest unmatched grant per platform account under the registry lock.
template <class Key>
class PendingAssignments
{
    struct Entry {
        QString id;
        qint64 since;
    };
    QHash<Key, Entry> entries_;

public:
    void record(const Key &key, const QString &id, bool known, qint64 now)
    {
        if (known)
        {
            entries_.remove(key);
            return;
        }
        auto it = entries_.find(key);
        if (it != entries_.end() && it->id == id)
        {
            return;
        }
        if (it == entries_.end() && entries_.size() >= 4096)
        {
            entries_.erase(entries_.begin());
        }
        entries_.insert(key, Entry{id, now});
    }

    void cancel(const Key &key, const QString &id)
    {
        auto it = entries_.find(key);
        if (it != entries_.end() && it->id == id)
        {
            entries_.erase(it);
        }
    }

    template <class Apply>
    void resolve(const QString &id, Apply apply)
    {
        for (auto it = entries_.begin(); it != entries_.end();)
        {
            if (it->id == id)
            {
                apply(it.key());
                it = entries_.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    int overdue(qint64 now) const
    {
        return std::count_if(entries_.cbegin(), entries_.cend(),
                             [now](const Entry &e) { return now - e.since >= 10000; });
    }
};

inline qint64 loadTimeMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace chatterino::seventv

// SPDX-License-Identifier: MIT

#include "providers/cyextv/CyexTvLookup.hpp"

#include "providers/potat/PotatRequestQueue.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include <algorithm>
#include <limits>

namespace chatterino::cyextv {
namespace {

constexpr qsizetype MAX_BATCH = 100;
constexpr qsizetype MAX_PENDING = 5000;
constexpr qint64 COALESCE_MS = 250;
constexpr qint64 SPACING_MS = 500;
constexpr qint64 MINUTE = 60000;

bool validId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 20 && id.front() != u'0' &&
           std::ranges::all_of(id, [](QChar c) {
               return c >= u'0' && c <= u'9';
           });
}

Badge parseBadge(const QJsonObject &item)
{
    Badge badge;
    const auto image = item.value("image").toObject();
    const auto name = item.value("name").toString().trimmed();
    if (name.isEmpty() || name.size() > 128 || !image.value("ready").toBool() ||
        image.value("kind").toString() != u"badge")
    {
        return {};
    }

    const auto files = image.value("files").toArray();
    constexpr std::array sizes{18, 36, 72};
    for (const auto &value : files)
    {
        const auto file = value.toObject();
        const auto width = file.value("width").toInt();
        const auto size = std::ranges::find(sizes, width);
        if (size == sizes.end() || file.value("height").toInt() != width ||
            file.value("format").toString() != u"webp" ||
            file.value("mime").toString() != u"image/webp" ||
            !file.value("is_static").isBool())
        {
            continue;
        }

        const auto text = file.value("url").toString();
        const QUrl url(text, QUrl::StrictMode);
        if (text.size() > 1024 || !url.isValid() || url.scheme() != u"https" ||
            url.host() != u"cdn.cyex.tv" || url.port(443) != 443 ||
            !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() ||
            !url.path().startsWith(u"/cosmetics/badges/") ||
            !url.path().endsWith(u".webp") || url.path().contains(u".."))
        {
            continue;
        }
        // Prefer the full file. is_static marks a still preview of animation.
        auto &slot = badge.urls[size - sizes.begin()];
        if (slot.isEmpty() || !file.value("is_static").toBool())
        {
            slot = text;
        }
    }
    if (!badge.urls.front().isEmpty())
    {
        badge.name = name;
    }
    return badge;
}

}  // namespace

std::optional<Catalog> parseCatalog(const QByteArray &body)
{
    if (body.size() > 8 * 1024 * 1024)
    {
        return std::nullopt;
    }
    const auto list = QJsonDocument::fromJson(body).object().value("badges");
    if (!list.isArray() || list.toArray().size() > 4096)
    {
        return std::nullopt;
    }
    Catalog result;
    for (const auto &value : list.toArray())
    {
        const auto item = value.toObject();
        const auto id = item.value("id").toString();
        if (!id.isEmpty() && id.size() <= 64)
        {
            auto badge = parseBadge(item);
            if (!badge.name.isEmpty())
            {
                result.insert(id, std::move(badge));
            }
        }
    }
    return result;
}

std::optional<Assignments> parseUsers(const QByteArray &body,
                                      const Catalog &catalog)
{
    if (body.size() > 64 * 1024)
    {
        return std::nullopt;
    }
    const auto list = QJsonDocument::fromJson(body).object().value("users");
    if (!list.isArray() || list.toArray().size() > MAX_BATCH)
    {
        return std::nullopt;
    }
    Assignments result;
    for (const auto &value : list.toArray())
    {
        const auto user = value.toObject();
        const auto id = user.value("platform_user_id").toString();
        const auto badge = user.value("badge_id").toString();
        if (validId(id) && catalog.contains(badge))
        {
            result.insert(id, badge);
        }
    }
    return result;
}

Lookup LookupQueue::lookup(const QString &id, qint64 now)
{
    if (!validId(id))
    {
        return {};
    }
    if (const auto *cached = this->cache_.object(id);
        cached && cached->expires > now)
    {
        return {.badge = cached->badge};
    }
    if (const auto found = this->pending_.value(id))
    {
        return {.pending = found};
    }
    if (this->pending_.size() >= MAX_PENDING)
    {
        return {};
    }
    const bool wake = this->order_.empty();
    if (wake)
    {
        this->batchAt_ = now + COALESCE_MS;
    }
    std::shared_ptr<Pending> pending;
    if (const auto *failed = this->failedRows_.object(id))
    {
        pending = failed->lock();
        this->failedRows_.remove(id);
    }
    if (!pending)
    {
        pending = std::make_shared<Pending>();
    }
    this->pending_.insert(id, pending);
    this->order_.push_back(id);
    return {.pending = std::move(pending), .wake = wake};
}

qint64 LookupQueue::waitMs(qint64 now) const
{
    auto due = this->catalogAt_;
    if (!this->order_.empty())
    {
        due = std::min(due, this->batchAt_);
    }
    return std::max(qint64{0}, std::max(due, this->nextStart_) - now);
}

bool LookupQueue::catalogDue(qint64 now) const
{
    return now >= this->catalogAt_;
}

Request LookupQueue::start(qint64 now)
{
    this->nextStart_ = now + SPACING_MS;
    if (this->catalogDue(now))
    {
        return {Request::Kind::Catalog, {}};
    }
    Request request{Request::Kind::Users, {}};
    while (!this->order_.empty() && request.ids.size() < MAX_BATCH)
    {
        request.ids.push_back(std::move(this->order_.front()));
        this->order_.pop_front();
    }
    return request;
}

void LookupQueue::catalogLoaded(qint64 now)
{
    this->catalogAt_ = now + 30 * MINUTE;
    this->failures_ = 0;
}

std::shared_ptr<Pending> LookupQueue::resolve(
    const QString &id, std::shared_ptr<const Emote> badge, qint64 now)
{
    this->failures_ = 0;
    this->attempts_ = 0;
    auto pending = this->pending_.take(id);
    if (pending)
    {
        const auto ttl = badge ? 10 * MINUTE : 5 * MINUTE;
        this->cache_.insert(id, new Cached{std::move(badge), now + ttl});
    }
    return pending;
}

void LookupQueue::failed(const QStringList &batch, int status,
                         const QByteArray &retry, qint64 now)
{
    // One shared deadline for the catalogue and all batches, including
    // requests queued during an outage. Never shorten the server's delay.
    qint64 delay = 5000LL << std::min(this->failures_, 6);
    this->failures_ = std::min(this->failures_ + 1, 6);
    if (status == 429 || status == 503)
    {
        const auto server = potat::detail::retryAfterMs(
            retry, QDateTime::currentDateTimeUtc());
        delay = std::max(delay, server.value_or(0));
    }
    this->nextStart_ =
        now + std::min(delay, std::numeric_limits<qint64>::max() - now);
    if (!batch.isEmpty())
    {
        if (++this->attempts_ < 3)
        {
            this->order_.insert(this->order_.begin(), batch.begin(), batch.end());
        }
        else
        {
            for (const auto &id : batch)
            {
                auto pending = this->pending_.take(id);
                if (pending.use_count() > 1)
                {
                    this->failedRows_.insert(id, new std::weak_ptr<Pending>(pending));
                }
            }
            this->attempts_ = 0;
        }
    }
}

void LookupQueue::clearUsers()
{
    this->cache_.clear();
    this->failedRows_.clear();
    this->order_.clear();
    this->pending_.clear();
    this->attempts_ = 0;
}

}  // namespace chatterino::cyextv

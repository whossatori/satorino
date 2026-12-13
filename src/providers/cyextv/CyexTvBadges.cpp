// SPDX-License-Identifier: MIT

#include "providers/cyextv/CyexTvBadges.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "messages/Image.hpp"
#include "messages/layouts/MessageLayoutContainer.hpp"
#include "messages/MessageElement.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QUrlQuery>

#include <algorithm>
#include <chrono>
#include <limits>

namespace chatterino {
namespace {

qint64 nowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
        .count();
}

// One shared result per outstanding chatter. Delegate to a real BadgeElement
// so even the first row gets normal image loading, hover and context menus.
class PendingBadge final : public MessageElement
{
public:
    static constexpr std::string_view TYPE = "pending-cyextv-badge";

    explicit PendingBadge(std::shared_ptr<cyextv::Pending> pending)
        : MessageElement(MessageElementFlag::BadgeCyexTv)
        , pending_(std::move(pending))
    {
    }

    void addToContainer(MessageLayoutContainer &container,
                        const MessageLayoutContext &ctx) override
    {
        if (this->pending_->resolved)
        {
            this->pending_->resolved->addToContainer(container, ctx);
        }
        else
        {
            this->pending_->displayed = true;
            container.pendingBadge = this->pending_;
        }
    }

    std::unique_ptr<MessageElement> clone() const override
    {
        auto copy = std::make_unique<PendingBadge>(this->pending_);
        copy->cloneFrom(*this);
        return copy;
    }

    std::string_view type() const override
    {
        return TYPE;
    }

private:
    std::shared_ptr<cyextv::Pending> pending_;
};

}  // namespace

void CyexTvBadges::initialize()
{
    this->timer_.setSingleShot(true);
    this->timer_.setTimerType(Qt::PreciseTimer);
    connect(&this->timer_, &QTimer::timeout, this, &CyexTvBadges::pump);

    this->layoutTimer_.setSingleShot(true);
    connect(&this->layoutTimer_, &QTimer::timeout, this, [] {
        if (!isAppAboutToQuit() && getSettings()->showBadgesCyexTv)
        {
            // Only rows with newly resolved badges need to rebuild.
            getApp()->getWindows()->layoutChannelViews();
        }
    });

    getSettings()->showBadgesCyexTv.connect(
        [this](bool enabled, auto) {
            if (enabled)
            {
                this->pump();
                return;
            }
            this->timer_.stop();
            this->layoutTimer_.stop();
            this->discard_ = this->inFlight_;
            std::lock_guard lock(this->mutex_);
            this->queue_.clearUsers();
        },
        this->connections_);
}

std::unique_ptr<MessageElement> CyexTvBadges::badgeFor(const QString &id)
{
    cyextv::Lookup lookup;
    {
        std::lock_guard lock(this->mutex_);
        if (!getSettings()->showBadgesCyexTv)
        {
            return {};
        }
        lookup = this->queue_.lookup(id, nowMs());
    }
    if (lookup.wake)
    {
        QMetaObject::invokeMethod(this, &CyexTvBadges::pump,
                                  Qt::QueuedConnection);
    }
    if (lookup.badge)
    {
        return std::make_unique<BadgeElement>(lookup.badge,
                                              MessageElementFlag::BadgeCyexTv);
    }
    if (lookup.pending)
    {
        return std::make_unique<PendingBadge>(std::move(lookup.pending));
    }
    return {};
}

void CyexTvBadges::pump()
{
    if (this->inFlight_ || isAppAboutToQuit() || !getSettings()->showBadgesCyexTv)
    {
        return;
    }
    cyextv::Request work{};
    {
        std::lock_guard lock(this->mutex_);
        const auto now = nowMs();
        const auto wait = this->queue_.waitMs(now);
        if (wait > 0)
        {
            this->timer_.start(static_cast<int>(
                std::min<qint64>(wait, std::numeric_limits<int>::max())));
            return;
        }
        work = this->queue_.start(now);
    }

    this->inFlight_ = true;
    this->discard_ = false;
    QUrl url(QStringLiteral("https://api.cyex.tv/v1/cosmetics"));
    if (work.kind == cyextv::Request::Kind::Users)
    {
        url.setPath(QStringLiteral("/v1/cosmetics/users"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("platform"), QStringLiteral("twitch"));
        query.addQueryItem(QStringLiteral("ids"), work.ids.join(u','));
        url.setQuery(query);
    }
    auto request = NetworkRequest(url)
                       .sensitive()
                       .header("Accept", "application/json")
                       .attribute(QNetworkRequest::CookieLoadControlAttribute,
                                  QNetworkRequest::Manual)
                       .attribute(QNetworkRequest::CookieSaveControlAttribute,
                                  QNetworkRequest::Manual)
                       .followRedirects(false)
                       .timeout(10000)
                       .caller(this);
    if (work.kind == cyextv::Request::Kind::Catalog && !this->etag_.isEmpty())
    {
        request = std::move(request).header("If-None-Match", this->etag_);
    }
    const auto handle = [this, work](const NetworkResult &result) {
        this->handleResponse(result, work);
    };
    std::move(request).onSuccess(handle).onError(handle).execute();
}

void CyexTvBadges::handleResponse(const NetworkResult &result,
                                  const cyextv::Request &request)
{
    const bool catalogRequest = request.kind == cyextv::Request::Kind::Catalog;
    const auto &batch = request.ids;
    const auto status = result.status().value_or(0);
    const bool ok = status == 200 && result.error() == QNetworkReply::NoError;
    if (ok && catalogRequest)
    {
        // Keep the shared request slot until the catalogue has been parsed.
        using Watcher = QFutureWatcher<std::optional<cyextv::Catalog>>;
        auto *watcher = new Watcher(this);
        connect(watcher, &Watcher::finished, this,
                [this, watcher, etag = result.etag()] {
                    watcher->deleteLater();
                    if (auto catalog = watcher->result())
                    {
                        this->catalog_ = std::move(*catalog);
                        this->emotes_.clear();
                        this->etag_ = etag;
                        std::lock_guard lock(this->mutex_);
                        this->queue_.catalogLoaded(nowMs());
                    }
                    else
                    {
                        std::lock_guard lock(this->mutex_);
                        this->queue_.failed({}, 200, {}, nowMs());
                    }
                    this->inFlight_ = false;
                    this->pump();
                });
        watcher->setFuture(QtConcurrent::run(cyextv::parseCatalog,
                                             result.getData()));
        return;
    }

    this->inFlight_ = false;
    if (catalogRequest && status == 304 && !this->etag_.isEmpty())
    {
        std::lock_guard lock(this->mutex_);
        this->queue_.catalogLoaded(nowMs());
    }
    else if (const auto users = ok && !this->discard_
                                    ? cyextv::parseUsers(result.getData(), this->catalog_)
                                    : std::nullopt)
    {
        bool refresh = false;
        for (const auto &id : batch)
        {
            const auto badge = this->emote(users->value(id));
            std::shared_ptr<cyextv::Pending> pending;
            {
                std::lock_guard lock(this->mutex_);
                pending = this->queue_.resolve(id, badge, nowMs());
            }
            if (badge && pending && pending.use_count() > 1)
            {
                pending->resolved = std::make_shared<BadgeElement>(
                    badge, MessageElementFlag::BadgeCyexTv);
                refresh |= pending->displayed;
            }
        }
        if (refresh && !this->layoutTimer_.isActive())
        {
            this->layoutTimer_.start(1000);
        }
    }
    else if (!this->discard_ || status == 429 || status == 503)
    {
        std::lock_guard lock(this->mutex_);
        this->queue_.failed(this->discard_ ? QStringList{} : batch, status,
                            result.retryAfter(), nowMs());
    }
    this->pump();
}

EmotePtr CyexTvBadges::emote(const QString &badgeId)
{
    if (const auto existing = this->emotes_.value(badgeId))
    {
        return existing;
    }
    const auto it = this->catalog_.constFind(badgeId);
    if (it == this->catalog_.cend())
    {
        return {};
    }
    const auto image = [&](int index) {
        const auto &url = it->urls[index];
        const int pixels = 18 << index;
        return url.isEmpty() ? Image::getEmpty()
                             : Image::fromUrl(Url{url}, 18.0 / pixels,
                                              QSize(pixels, pixels));
    };
    auto badge = std::make_shared<const Emote>(Emote{
        .name = EmoteName{QStringLiteral("cyextv:") + badgeId},
        .images = ImageSet{image(0), image(1), image(2)},
        .tooltip = Tooltip{it->name.toHtmlEscaped()},
        .homePage = Url{},
        .id = EmoteId{badgeId},
    });
    this->emotes_.insert(badgeId, badge);
    return badge;
}

}  // namespace chatterino

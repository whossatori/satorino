// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/notifications/SatorinoLiveNotifications.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "singletons/Settings.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/Toasts.hpp"

#include <QJsonDocument>
#include <QUrl>

#include <utility>

namespace chatterino::satorino {

namespace {

DiscordEvents discordEvents()
{
    const auto *settings = getSettings();
    return {settings->satorinoLiveDiscordEnabled.getValue(),
            settings->satorinoDiscordGoLive.getValue(),
            settings->satorinoDiscordTitle.getValue(),
            settings->satorinoDiscordOffline.getValue()};
}

QString eventPing(LiveEvent event)
{
    const auto *settings = getSettings();
    switch (event)
    {
        case LiveEvent::GoLive:
            return settings->satorinoLiveDiscordUserId.getValue().trimmed();
        case LiveEvent::Title:
            return settings->satorinoDiscordTitlePing.getValue().trimmed();
        case LiveEvent::Offline:
            return settings->satorinoDiscordOfflinePing.getValue().trimmed();
    }
    return {};
}

bool suppressed()
{
    return getApp()->getStreamerMode()->isEnabled() &&
           getSettings()->streamerModeSuppressLiveNotifications;
}

}  // namespace

LiveNotifications::LiveNotifications()
{
    this->clock_.start();
    getSettings()->satorinoLiveAllOpen.connect(
        [this](auto, auto) { this->updateSelection(); }, this->connections_);
    this->titleTimer_.setSingleShot(true);
    this->titleTimer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&this->titleTimer_, &QTimer::timeout, this,
                     &LiveNotifications::publishTitles);
    const auto cancelTitles = [this](auto, auto) {
        this->titleTimer_.stop();
        this->tracker_.cancelTitles();
    };
    getSettings()->satorinoLiveDiscordEnabled.connect(cancelTitles, this->connections_);
    getSettings()->satorinoDiscordTitle.connect(cancelTitles, this->connections_);
    this->timer_.setSingleShot(true);
    this->timer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&this->timer_, &QTimer::timeout, this, [this] {
        this->pump();
    });
}

bool LiveNotifications::isWatched(const QString &login) const
{
    return this->watched_.contains(normalizedLogin(login));
}

void LiveNotifications::setWatched(const QStringList &logins)
{
    if (this->manual_ != logins)
    {
        this->manual_ = logins;
        this->updateSelection();
    }
}

void LiveNotifications::setSplit(const QObject *split, const QStringList &logins)
{
    for (const auto &name : this->open_.update(split, logins))
    {
        this->tracker_.resetBaseline(name);
    }
    this->updateSelection();
}

void LiveNotifications::updateSelection()
{
    this->watched_ = this->open_.selected(
        this->manual_, getSettings()->satorinoLiveAllOpen.getValue());
    this->tracker_.retain(this->watched_);
}

void LiveNotifications::observe(const QString &login,
                                const std::optional<HelixStream> &stream)
{
    assertInGuiThread();
    const auto name = normalizedLogin(login);
    if (!this->watched_.contains(name))
    {
        return;
    }
    const bool mute = suppressed();
    const auto events = discordEvents();
    StreamObservation observation;
    if (stream)
    {
        observation = {true, stream->id, stream->title,
                       QDateTime::fromString(stream->startedAt, Qt::ISODate)};
    }
    const auto transition = this->tracker_.update(
        name, observation, this->clock_.elapsed(), QDateTime::currentDateTimeUtc(),
        !mute && events.allows(LiveEvent::Title));
    if (mute)
    {
        return;
    }
    if (transition.titlePending && !this->titleTimer_.isActive())
    {
        this->titleTimer_.start(GoLiveTracker::TITLE_QUIET_MS);
    }
    if (transition.offline && events.allows(LiveEvent::Offline))
    {
        this->sendEvent(LiveEvent::Offline, name,
                        offlineMessage(name, transition.duration));
    }
    if (!transition.goLive)
    {
        return;
    }
    if (getSettings()->satorinoLiveDesktop.getValue())
    {
        getApp()->getToasts()->sendChannelNotification(name, stream->title);
    }
    if (events.allows(LiveEvent::GoLive))
    {
        const auto ping = eventPing(LiveEvent::GoLive);
        this->enqueue({getSettings()->satorinoLiveDiscordUrl.getValue().trimmed(),
                       ping,
                       liveWebhookMessage(name, stream->userName, stream->title,
                                          stream->gameName, ping),
                       0, false, {}, name, LiveEvent::GoLive});
    }
}

void LiveNotifications::sendEvent(LiveEvent event, const QString &name,
                                  const QString &body)
{
    const auto ping = eventPing(event);
    this->enqueue({getSettings()->satorinoLiveDiscordUrl.getValue().trimmed(),
                   ping, discordEventMessage(body, ping),
                   0, false, {}, name, event});
}

void LiveNotifications::publishTitles()
{
    int next = 0;
    const auto changes = this->tracker_.takeTitles(this->clock_.elapsed(), next);
    if (next > 0)
    {
        this->titleTimer_.start(next);
    }
    if (suppressed() || !discordEvents().allows(LiveEvent::Title))
    {
        return;
    }
    for (const auto &change : changes)
    {
        this->sendEvent(LiveEvent::Title, change.login,
                        change.login + " changed title: " + change.before +
                            QStringLiteral(" \u2192 ") + change.after);
    }
}

void LiveNotifications::test(std::function<void(QString)> result)
{
    // Explicit user action; may test without enabling automatic go-live delivery.
    const auto ping = eventPing(LiveEvent::GoLive);
    this->enqueue(
        {getSettings()->satorinoLiveDiscordUrl.getValue().trimmed(),
         ping,
         discordEventMessage("satorino webhook test. Notifications work "
                               "only while satorino is running.",
                               ping),
         0,
         true,
         std::move(result),
         {}});
}

void LiveNotifications::enqueue(Pending item)
{
    assertInGuiThread();
    if (!discordWebhookValid(item.endpoint) || this->queue_.size() >= 16)
    {
        const auto message =
            !discordWebhookValid(item.endpoint)
                ? QString("Invalid Discord webhook URL. Use an HTTPS Discord "
                          "webhook endpoint.")
                : QString("Discord notification queue is full.");
        if (item.result)
        {
            item.result(message);
        }
        qCWarning(chatterinoNotification)
            << "Discord notification rejected (invalid endpoint or full queue)";
        return;
    }
    this->queue_.push_back(std::move(item));
    if (!this->active_ && !this->timer_.isActive())
    {
        this->pump();
    }
}

void LiveNotifications::pump()
{
    if (this->active_ || this->queue_.empty())
    {
        return;
    }
    const auto wait = this->pacing_.waitMs(this->clock_.elapsed());
    if (wait > 0)
    {
        this->timer_.start(wait);
        return;
    }
    auto &item = this->queue_.front();
    if ((!item.test && (!discordEvents().allows(item.event) || suppressed() ||
                        !this->watched_.contains(item.login))) ||
        item.endpoint !=
            getSettings()->satorinoLiveDiscordUrl.getValue().trimmed() ||
        item.ping != eventPing(item.event))
    {
        this->finish("Discord notification cancelled after settings changed.");
        return;
    }
    if (!discordWebhookValid(item.endpoint))
    {
        this->finish("Invalid Discord webhook URL.");
        return;
    }
    this->active_ = true;
    NetworkRequest(QUrl(item.endpoint), NetworkRequestType::Post)
        .sensitive()
        .followRedirects(false)
        .timeout(15'000)
        .caller(this)
        .json(item.body)
        .onSuccess([this](const NetworkResult &result) {
            this->completed(result);
        })
        .onError([this](const NetworkResult &result) {
            this->completed(result);
        })
        .execute();
}

void LiveNotifications::completed(const NetworkResult &result)
{
    this->active_ = false;
    if (this->queue_.empty())
    {
        return;
    }
    const int status = result.status().value_or(0);
    auto retryAfter = result.retryAfter();
    if (status == 429 && retryAfter.isEmpty())
    {
        // Parse only retry metadata; never display/log a response body.
        const auto json = QJsonDocument::fromJson(result.getData()).object();
        if (json.value("retry_after").isDouble())
        {
            retryAfter =
                QByteArray::number(json.value("retry_after").toDouble());
        }
    }
    auto &item = this->queue_.front();
    const auto now = this->clock_.elapsed();
    const bool retry = this->pacing_.completed(
        status, item.retries, retryAfter, now, QDateTime::currentDateTimeUtc());
    if (status >= 200 && status < 300)
    {
        this->finish("Discord message sent.");
        return;
    }
    if (retry)
    {
        ++item.retries;
        this->timer_.start(this->pacing_.waitMs(now));
        qCWarning(chatterinoNotification)
            << "Discord notification retry scheduled; HTTP status" << status;
        return;
    }
    qCWarning(chatterinoNotification)
        << "Discord notification failed; HTTP status" << status;
    this->finish(
        status == 0
            ? QString("Discord delivery failed (network error or timeout).")
            : "Discord delivery failed (HTTP status " +
                  QString::number(status) + ").");
}

void LiveNotifications::finish(const QString &message)
{
    auto result = std::move(this->queue_.front().result);
    this->queue_.pop_front();
    this->active_ = false;
    if (result)
    {
        result(message);
    }
    if (!this->queue_.empty())
    {
        this->timer_.start(this->pacing_.waitMs(this->clock_.elapsed()));
    }
}

}  // namespace chatterino::satorino

// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/badges/BadgeFarmer.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchAccountManager.hpp"
#include "singletons/Settings.hpp"

#include <QDateTime>
#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QStringBuilder>
#include <QUrlQuery>

#include <algorithm>
#include <utility>

// Requests of the badge farmer, based on
// https://github.com/FrostyDeFreeze/twitch-badge-farmer
// Copyright (c) 2026 FrostyDeFreeze (MIT)

namespace chatterino::satorino {

using namespace Qt::StringLiterals;

namespace {

constexpr int WATCH_INTERVAL_MS = 20'000;
constexpr int REQUEST_TIMEOUT_MS = 15'000;
constexpr qint64 MINUTE_MS = 60'000;
constexpr qint64 CATALOG_INTERVAL_MS = 5 * MINUTE_MS;
constexpr qint64 BUSY_LIMIT_MS = 5 * MINUTE_MS;
constexpr qint64 CHANNEL_CACHE_MS = 5 * MINUTE_MS;
/// Twitch counts minutes with a delay of a few minutes at most.
constexpr qint64 STALL_LIMIT_MS = 6 * MINUTE_MS;
constexpr qint64 GRANT_LIMIT_MS = 30 * MINUTE_MS;
constexpr int MAX_FAILURES = 3;
constexpr size_t MAX_STREAMS = 15;
constexpr int MAX_CATEGORIES = 12;
constexpr int MAX_CHANNELS = 100;

constexpr auto USER_AGENT =
    "Mozilla/5.0 (Linux; Android 7.1; Smart Box C1) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/108.0.0.0 Safari/537.36";
constexpr auto CATALOG_URL = "https://api.streamdatabase.com/events";

const QString STREAM_FIELDS =
    u"id type viewersCount broadcaster { id login } game { id }"_s;

const QString REWARD_GROUPS = uR"(
    id startAt endAt
    rewardGroups {
        id track lane
        progressCriteria {
            requirementType
            requirements { minutesWatched subs turboSubs }
            repeatableConfig {
                repeatableTimes
                resetIntervalSeconds
                shouldCompleteAllRepeatsToEarn
            }
        }
        self {
            status currentMinutesWatched grantCount nextEligibleAt
            currentWindow { startedAt expiresAt }
            hasPreconditionsMet
            earnedReward { id }
        }
        rewards {
            distributionType
            dropDetail { badge { setID version } }
            pool {
                rewards {
                    distributionType
                    dropDetail { badge { setID version } }
                }
            }
        }
    })"_s;

const QString ACCOUNT_QUERY =
    uR"(query BadgeFarmerAccount($login: String!) {
    currentUser {
        id
        inventory {
            dropCampaignsInProgress {
                id startAt endAt
                game { id }
                allow { channels { id } }
                timeBasedDrops {
                    id startAt endAt requiredMinutesWatched requiredSubs
                    self {
                        currentMinutesWatched isClaimed hasPreconditionsMet
                    }
                    benefitEdges { benefit { name } }
                }
            }
            viewerRewardDropCampaignsInProgress {)"_s %
    REWARD_GROUPS % uR"(}
        }
    }
    channelViewer(channelLogin: $login, userLogin: $login) {
        earnedBadges { setID version }
    }
})"_s;

QPointer<BadgeFarmer> currentInstance;

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString timeText(qint64 time)
{
    return QLocale().toString(QDateTime::fromMSecsSinceEpoch(time),
                              u"d MMM, hh:mm"_s);
}

QJsonObject makeQuery(const QString &query, const QJsonObject &variables = {})
{
    return {{u"query"_s, query}, {u"variables"_s, variables}};
}

QJsonObject makePersistedQuery(const QString &name, const QString &hash,
                               const QJsonObject &variables)
{
    const QJsonObject persisted{{u"version"_s, 1}, {u"sha256Hash"_s, hash}};
    return {
        {u"operationName"_s, name},
        {u"variables"_s, variables},
        {u"extensions"_s, QJsonObject{{u"persistedQuery"_s, persisted}}},
    };
}

/// Twitch IDs are numbers. Checked because they end up in a query.
bool isNumber(const QString &id)
{
    return !id.isEmpty() && std::ranges::all_of(id, [](QChar c) {
        return c >= u'0' && c <= u'9';
    });
}

void addStream(std::vector<FarmStream> &streams, const QJsonObject &node,
               const QJsonObject &broadcaster, const FarmBadge &badge)
{
    FarmStream stream{
        .channelId = broadcaster["id"_L1].toString(),
        .login = broadcaster["login"_L1].toString(),
        .categoryId = node["game"_L1]["id"_L1].toString(),
        .viewers = node["viewersCount"_L1].toInt(),
    };
    if (stream.channelId.isEmpty() || stream.login.isEmpty() ||
        node["type"_L1].toString() != u"live" ||
        (!badge.categories.isEmpty() &&
         !badge.categories.contains(stream.categoryId)) ||
        std::ranges::find(streams, stream.channelId, &FarmStream::channelId) !=
            streams.end())
    {
        return;
    }
    streams.push_back(std::move(stream));
}

}  // namespace

BadgeFarmer::BadgeFarmer(QObject *parent)
    : QObject(parent)
{
    currentInstance = this;

    this->timer_.setInterval(WATCH_INTERVAL_MS);
    QObject::connect(&this->timer_, &QTimer::timeout, this,
                     &BadgeFarmer::step);

    getSettings()->satorinoBadgeFarmerEnabled.connect(
        [this] {
            this->cancel();
            this->attempts_.clear();
            this->status_.clear();
            this->step();
        },
        this->connections_, false);
    getSettings()->satorinoBadgeFarmerBadges.connect(
        [this] {
            this->step();
        },
        this->connections_, false);
    this->accountConnection_ =
        getApp()->getAccounts()->twitch.currentUserChanged.connect([this] {
            this->reset();
        });
    this->reset();
}

BadgeFarmer *BadgeFarmer::instance()
{
    return currentInstance;
}

void BadgeFarmer::enable()
{
    assertInGuiThread();

    // Badges that are done or gone would leave nothing to do.
    QStringList selected;
    for (const auto &key : getSettings()->satorinoBadgeFarmerBadges.getValue())
    {
        const auto *item = this->find(key);
        if (item != nullptr && item->state.status != FarmStatus::Owned &&
            item->state.status != FarmStatus::TooLate)
        {
            selected.append(key);
        }
    }
    if (!this->items_.empty())
    {
        getSettings()->satorinoBadgeFarmerBadges = selected;
    }
    getSettings()->satorinoBadgeFarmerSince = QString::number(nowMs());
    getSettings()->satorinoBadgeFarmerEnabled = true;
}

void BadgeFarmer::disable()
{
    assertInGuiThread();

    getSettings()->satorinoBadgeFarmerEnabled = false;
}

void BadgeFarmer::setVisible(bool visible)
{
    this->visible_ = visible;
    if (visible)
    {
        this->step();
    }
}

void BadgeFarmer::refresh()
{
    this->nextCatalog_ = 0;
    this->nextAccount_ = 0;
    this->step();
}

const std::vector<BadgeFarmer::Item> &BadgeFarmer::items() const
{
    return this->items_;
}

bool BadgeFarmer::isLoading() const
{
    if (this->catalog_.empty())
    {
        return this->catalogError_.isEmpty();
    }
    return this->accountLoadedAt_ == 0 && this->accountError_.isEmpty();
}

QString BadgeFarmer::status() const
{
    if (!this->catalogError_.isEmpty())
    {
        return this->catalogError_;
    }
    if (!this->accountError_.isEmpty())
    {
        return this->accountError_;
    }
    return this->status_;
}

QString BadgeFarmer::activeKey() const
{
    return this->active_ ? this->active_->key : QString{};
}

void BadgeFarmer::cancel()
{
    ++this->generation_;
    this->busy_ = false;
    this->active_.reset();
    // Their answers are ignored now.
    this->nextAccount_ = 0;
    if (this->catalog_.empty())
    {
        this->nextCatalog_ = 0;
    }
}

void BadgeFarmer::reset()
{
    assertInGuiThread();

    this->cancel();
    this->status_.clear();
    this->attempts_.clear();
    this->doneWindows_.clear();
    this->skippedChannels_.clear();
    this->channelCampaigns_.clear();
    this->lanes_.clear();
    this->owned_.clear();
    this->campaigns_ = {};
    this->accountLoadedAt_ = 0;
    this->accountError_.clear();
    this->token_.clear();

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    this->userId_ = account->isAnon() ? QString{} : account->getUserId();
    this->login_ =
        account->isAnon() ? QString{} : account->getUserName().toLower();
    this->step();
}

void BadgeFarmer::step()
{
    assertInGuiThread();

    const bool enabled = getSettings()->satorinoBadgeFarmerEnabled;
    if (isAppAboutToQuit() || (!enabled && !this->visible_))
    {
        this->timer_.stop();
        return;
    }
    if (!this->timer_.isActive())
    {
        this->timer_.start();
    }

    const auto now = nowMs();
    if (this->busy_)
    {
        if (now - this->busySince_ < BUSY_LIMIT_MS)
        {
            return;
        }
        this->cancel();
    }

    if (now >= this->nextCatalog_)
    {
        this->loadCatalog();
        return;
    }
    if (now >= this->nextAccount_ && this->loadAccount())
    {
        return;
    }

    this->evaluate(now);
    if (enabled)
    {
        if (this->catalog_.empty() || this->accountLoadedAt_ == 0)
        {
            this->setStatus(u"Loading badges..."_s);
        }
        else
        {
            this->farm(now);
        }
    }
    this->changed.invoke();
}

void BadgeFarmer::farm(qint64 now)
{
    const auto isReady = [&](const Item &item) {
        return item.state.status == FarmStatus::Ready &&
               this->isWanted(item.badge) &&
               this->attempts_.value(item.badge.key).deferUntil <= now;
    };

    const Item *item = nullptr;
    if (this->active_)
    {
        item = this->find(this->active_->key);
        if (item == nullptr || !isReady(*item))
        {
            this->active_.reset();
            item = nullptr;
        }
    }
    if (item == nullptr)
    {
        for (const auto &candidate : this->items_)
        {
            if (isReady(candidate) &&
                (item == nullptr || farmBefore(candidate.badge, candidate.state,
                                               item->badge, item->state)))
            {
                item = &candidate;
            }
        }
        if (item == nullptr)
        {
            this->idle(now);
            return;
        }
        this->active_ = Active{.key = item->badge.key};
        if (item->state.started)
        {
            this->active_->minutes = item->state.minutes;
            this->active_->completedDays = item->state.completedDays;
        }
    }

    if (this->active_->stream)
    {
        this->watch();
    }
    else
    {
        this->setStatus(u"Looking for a stream for "_s % item->badge.title);
        // Copied, because the items change while requests are running.
        const auto badge = item->badge;
        this->findStream(badge);
    }
}

void BadgeFarmer::idle(qint64 now)
{
    const auto selected = getSettings()->satorinoBadgeFarmerBadges.getValue();
    bool remaining = false;
    qint64 nextDay = 0;
    QString note;
    QString finishing;

    for (const auto &item : this->items_)
    {
        if (!this->isWanted(item.badge))
        {
            continue;
        }
        auto &attempt = this->attempts_[item.badge.key];
        switch (item.state.status)
        {
            case FarmStatus::Ready:
                remaining = true;
                if (note.isEmpty())
                {
                    note = attempt.note;
                }
                break;
            case FarmStatus::WaitingForDay:
                remaining = true;
                if (nextDay == 0 || item.state.until < nextDay)
                {
                    nextDay = item.state.until;
                }
                break;
            case FarmStatus::Finishing:
                if (attempt.finishingSince == 0)
                {
                    attempt.finishingSince = now;
                }
                if (now - attempt.finishingSince < GRANT_LIMIT_MS)
                {
                    remaining = true;
                    finishing = item.badge.title;
                }
                break;
            case FarmStatus::Upcoming:
                // Only worth waiting for if it was picked.
                if (selected.contains(item.badge.key))
                {
                    remaining = true;
                    if (nextDay == 0 || item.state.until < nextDay)
                    {
                        nextDay = item.state.until;
                    }
                }
                break;
            case FarmStatus::Locked:
            case FarmStatus::TooLate:
            case FarmStatus::Owned:
                break;
        }
    }

    if (!finishing.isEmpty())
    {
        this->setStatus(u"Waiting for Twitch to give you "_s % finishing);
    }
    else if (!note.isEmpty())
    {
        this->setStatus(note);
    }
    else if (nextDay > 0)
    {
        this->setStatus(u"Nothing to watch until "_s % timeText(nextDay));
    }
    else if (remaining)
    {
        this->setStatus(u"Waiting to try again"_s);
    }
    else if (getSettings()->satorinoBadgeFarmerStopWhenDone)
    {
        // Turning it off clears the status.
        getSettings()->satorinoBadgeFarmerEnabled = false;
        this->setStatus(
            u"Finished, so the badge farmer turned itself off"_s);
    }
    else
    {
        this->setStatus(u"Finished, waiting for new badges"_s);
    }
}

void BadgeFarmer::begin()
{
    this->busy_ = true;
    this->busySince_ = nowMs();
}

void BadgeFarmer::finish(bool stepAgain)
{
    this->busy_ = false;
    if (stepAgain)
    {
        this->step();
    }
    else
    {
        this->changed.invoke();
    }
}

template <typename... Args>
std::function<void(Args...)> BadgeFarmer::guard(
    std::function<void(Args...)> callback)
{
    return [self = QPointer<BadgeFarmer>(this), generation = this->generation_,
            callback = std::move(callback)](Args... args) {
        if (self && self->generation_ == generation && !isAppAboutToQuit())
        {
            callback(args...);
        }
    };
}

void BadgeFarmer::gql(const QJsonObject &payload, bool authorized,
                      JsonCallback onSuccess, ErrorCallback onError)
{
    const auto success = this->guard(std::move(onSuccess));
    const auto error = this->guard(std::move(onError));

    auto request =
        NetworkRequest("https://gql.twitch.tv/gql", NetworkRequestType::Post)
            .timeout(REQUEST_TIMEOUT_MS)
            .hideRequestBody()
            .header("Client-Id", MoltorinoAuth::twitchTvClientId())
            .header("User-Agent", USER_AGENT)
            .json(payload);
    if (authorized)
    {
        request = std::move(request).header("Authorization",
                                            QString("OAuth " + this->token_));
    }
    std::move(request)
        .onSuccess([success, error](const NetworkResult &result) {
            const auto root = result.parseJson();
            const auto data = root["data"_L1].toObject();
            const auto errors = root["errors"_L1].toArray();
            // Partial answers are fine.
            const bool useful =
                std::ranges::any_of(data.keys(), [&](const QString &key) {
                    return !data[key].isNull();
                });
            if (!useful && !errors.isEmpty())
            {
                error(errors.first()["message"_L1].toString(
                    u"Twitch rejected the request"_s));
                return;
            }
            if (data.isEmpty())
            {
                error(u"Twitch sent an unexpected answer"_s);
                return;
            }
            success(data);
        })
        .onError([error](const NetworkResult &result) {
            const auto message = result.parseJson()["message"_L1].toString();
            error(message.isEmpty() ? result.formatError() : message);
        })
        .execute();
}

void BadgeFarmer::getPlaylist(const QUrl &url,
                              std::function<void(const QString &)> onSuccess,
                              ErrorCallback onError)
{
    const auto success = this->guard(std::move(onSuccess));
    const auto error = this->guard(std::move(onError));
    NetworkRequest(url)
        .timeout(REQUEST_TIMEOUT_MS)
        .sensitive()  // the address contains a token
        .header("User-Agent", USER_AGENT)
        .onSuccess([success](const NetworkResult &result) {
            success(QString::fromUtf8(result.getData()));
        })
        .onError([error](const NetworkResult &result) {
            error(result.formatError());
        })
        .execute();
}

void BadgeFarmer::loadCatalog()
{
    this->begin();
    this->nextCatalog_ = nowMs() + CATALOG_INTERVAL_MS;

    const auto failed = this->guard(std::function<void()>([this] {
        this->nextCatalog_ = nowMs() + MINUTE_MS;
        // An old list still works.
        if (this->catalog_.empty())
        {
            this->catalogError_ =
                u"Couldn't load the badges. Trying again in a minute."_s;
        }
        this->finish(true);
    }));
    const auto loaded = this->guard(
        std::function<void(const QJsonObject &)>([this,
                                                  failed](const auto &root) {
            auto catalog = parseFarmCatalog(root, nowMs());
            if (!catalog)
            {
                failed();
                return;
            }
            this->catalogError_.clear();
            this->catalog_ = std::move(*catalog);
            this->finish(true);
        }));

    NetworkRequest(CATALOG_URL)
        .timeout(REQUEST_TIMEOUT_MS)
        .onSuccess([loaded](const NetworkResult &result) {
            loaded(result.parseJson());
        })
        .onError([failed](const NetworkResult & /*result*/) {
            failed();
        })
        .execute();
}

bool BadgeFarmer::loadAccount()
{
    const auto now = nowMs();
    const bool watching = this->active_ && this->active_->stream;
    this->nextAccount_ = now + (watching ? MINUTE_MS : 2 * MINUTE_MS);

    QString error;
    const auto auth = this->userId_.isEmpty()
                          ? MoltorinoAuthToken{}
                          : MoltorinoAuth::resolveSelectedUserToken(&error);
    if (!auth.hasToken())
    {
        this->nextAccount_ = now + WATCH_INTERVAL_MS;
        this->accountLoadedAt_ = 0;
        this->accountError_ =
            error.isEmpty() ? MoltorinoAuth::authRequiredMessage(
                                  u"the badge farmer"_s)
                            : error;
        return false;
    }
    this->token_ = auth.token;

    this->begin();
    this->gql(
        makeQuery(ACCOUNT_QUERY, {{u"login"_s, this->login_}}), true,
        [this](const QJsonObject &data) {
            this->handleAccount(data);
            this->finish(true);
        },
        [this](const QString &message) {
            // Old progress still works for a while.
            if (nowMs() - this->accountLoadedAt_ > CATALOG_INTERVAL_MS)
            {
                this->accountLoadedAt_ = 0;
                this->accountError_ = MoltorinoAuth::normalizeAuthError(
                    u"the badge farmer"_s, message);
            }
            this->finish(true);
        });
    return true;
}

void BadgeFarmer::handleAccount(const QJsonObject &data)
{
    const auto user = data["currentUser"_L1];
    const auto earned = data["channelViewer"_L1]["earnedBadges"_L1];
    if (user["id"_L1].toString() != this->userId_)
    {
        this->accountLoadedAt_ = 0;
        this->accountError_ =
            MoltorinoAuth::authExpiredMessage(u"the badge farmer"_s);
        return;
    }
    if (!earned.isArray())
    {
        this->accountLoadedAt_ = 0;
        this->accountError_ =
            u"Twitch didn't send your badges. Trying again soon."_s;
        return;
    }

    const auto now = nowMs();
    this->accountError_.clear();
    this->accountLoadedAt_ = now;

    this->owned_.clear();
    for (const auto &badge : earned.toArray())
    {
        this->owned_.insert(badge["setID"_L1].toString() % u':' %
                            badge["version"_L1].toVariant().toString());
    }

    const auto inventory = user["inventory"_L1];
    auto campaigns = inventory["dropCampaignsInProgress"_L1].toArray();
    for (const auto &campaign :
         inventory["viewerRewardDropCampaignsInProgress"_L1].toArray())
    {
        campaigns.append(campaign);
    }

    // Twitch may start over with zero minutes after a day is done. Remember
    // the end of that day, so that it's not watched twice.
    for (const auto &badge : this->catalog_)
    {
        if (badge.days == 0)
        {
            continue;
        }
        const auto before = findDailyReward(badge.key, this->campaigns_, now);
        const auto after = findDailyReward(badge.key, campaigns, now);
        if (before && after && after->windowEndsAt != 0 &&
            before->windowEndsAt == after->windowEndsAt &&
            after->completedDays > before->completedDays)
        {
            this->doneWindows_.insert(badge.key, after->windowEndsAt);
        }
    }
    this->campaigns_ = campaigns;

    if (!this->active_)
    {
        return;
    }
    for (const auto &badge : this->catalog_)
    {
        if (badge.key != this->active_->key)
        {
            continue;
        }
        const auto progress = findFarmProgress(badge, campaigns, now);
        if (progress && (progress->minutes != this->active_->minutes ||
                         progress->completedDays !=
                             this->active_->completedDays))
        {
            this->active_->minutes = progress->minutes;
            this->active_->completedDays = progress->completedDays;
            this->active_->uncountedMs = 0;
            this->attempts_[badge.key].stalls = 0;
        }
    }
}

void BadgeFarmer::evaluate(qint64 now)
{
    this->items_.clear();
    for (const auto &badge : this->catalog_)
    {
        this->items_.push_back({
            .badge = badge,
            .state = evaluateFarmBadge(badge, this->owned_, this->campaigns_,
                                       this->doneWindows_.value(badge.key),
                                       now),
        });
    }
}

void BadgeFarmer::findStream(const FarmBadge &badge)
{
    QString query;
    if (!badge.channels.isEmpty())
    {
        query = u"query BadgeFarmerStreams($ids: [ID!]!) { users(ids: $ids) "
                "{ id login stream { id type viewersCount game { id } } } }"_s;
    }
    else if (!badge.categories.isEmpty())
    {
        const int perCategory = badge.categories.size() > 3 ? 5 : 20;
        int index = 0;
        for (const auto &id : badge.categories)
        {
            if (index < MAX_CATEGORIES && isNumber(id))
            {
                query += u"g%1: game(id: \"%2\") { streams(first: %3, "
                         "options: {sort: VIEWER_COUNT}) { edges { node { %4 } "
                         "} } } "_s.arg(QString::number(index), id,
                                        QString::number(perCategory),
                                        STREAM_FIELDS);
                ++index;
            }
        }
        query = u"query BadgeFarmerStreams { "_s % query % u'}';
    }
    else
    {
        query = u"query BadgeFarmerStreams { g0: streams(first: 20, options: "
                "{sort: VIEWER_COUNT}) { edges { node { "_s %
                STREAM_FIELDS % u" } } } }";
    }

    QJsonObject variables;
    if (!badge.channels.isEmpty())
    {
        variables[u"ids"_s] = QJsonArray::fromStringList(
            badge.channels.mid(0, MAX_CHANNELS));
    }

    this->begin();
    this->gql(
        makeQuery(query, variables), false,
        [this, badge](const QJsonObject &data) {
            const auto search = std::make_shared<Search>();
            search->badge = badge;
            for (const auto &value : data["users"_L1].toArray())
            {
                const auto user = value.toObject();
                addStream(search->streams, user["stream"_L1].toObject(), user,
                          badge);
            }
            for (const auto &key : data.keys())
            {
                const auto group = data[key];
                const auto edges =
                    group["edges"_L1].isArray()
                        ? group["edges"_L1].toArray()
                        : group["streams"_L1]["edges"_L1].toArray();
                for (const auto &edge : edges)
                {
                    const auto node = edge["node"_L1].toObject();
                    addStream(search->streams, node,
                              node["broadcaster"_L1].toObject(), badge);
                }
            }

            const auto now = nowMs();
            std::erase_if(search->streams, [&](const FarmStream &stream) {
                return this->skippedChannels_.value(stream.channelId) > now;
            });
            std::ranges::sort(search->streams, std::ranges::greater{},
                              &FarmStream::viewers);
            if (search->streams.empty())
            {
                this->defer(MINUTE_MS,
                            u"No stream for "_s % badge.title %
                                u" is live right now"_s);
                this->finish(true);
                return;
            }
            this->tryStream(search);
        },
        [this](const QString &error) {
            this->searchFailed(error);
        });
}

void BadgeFarmer::tryStream(const std::shared_ptr<Search> &search)
{
    const auto &badge = search->badge;
    if (search->next >= std::min(search->streams.size(), MAX_STREAMS))
    {
        if (search->fallback && badge.days == 0)
        {
            // Some Drops count without being listed anywhere. Without any
            // progress it's stopped after a few minutes.
            const auto fallback = *search->fallback;
            this->startStream(fallback);
            return;
        }
        this->defer(5 * MINUTE_MS, u"No live stream counts for "_s %
                                       badge.title % u" right now"_s);
        this->finish(true);
        return;
    }

    const auto stream = search->streams[search->next];
    ++search->next;

    if (badge.days == 0)
    {
        this->gql(
            makePersistedQuery(
                u"DropsHighlightService_AvailableDrops"_s,
                u"782dad0f032942260171d2d80a654f88bdd0c5a9dddc392e9bc92218a0f42d20"_s,
                {{u"channelID"_s, stream.channelId}}),
            false,
            [this, search, stream](const QJsonObject &data) {
                const auto listed =
                    data["channel"_L1]["viewerDropCampaigns"_L1];
                if (listed.isArray())
                {
                    if (streamHasFarmDrop(search->badge, stream,
                                          listed.toArray(), this->campaigns_,
                                          nowMs()))
                    {
                        this->startStream(stream);
                        return;
                    }
                    if (!search->fallback)
                    {
                        search->fallback = stream;
                    }
                }
                this->tryStream(search);
            },
            [this](const QString &error) {
                this->searchFailed(error);
            });
        return;
    }

    const auto cached = this->channelCampaigns_.constFind(stream.channelId);
    if (cached != this->channelCampaigns_.constEnd() && cached->until > nowMs())
    {
        const auto campaigns = cached->campaigns;
        this->tryDailyReward(search, stream, campaigns);
        return;
    }
    const auto query =
        u"query BadgeFarmerRewards($channelID: ID!) { "
        "channelDropCampaignsProgress(channelID: $channelID) {"_s %
        REWARD_GROUPS % u"} }"_s;
    this->gql(
        makeQuery(query, {{u"channelID"_s, stream.channelId}}), true,
        [this, search, stream](const QJsonObject &data) {
            const auto campaigns =
                data["channelDropCampaignsProgress"_L1].toArray();
            this->channelCampaigns_.insert(
                stream.channelId,
                {.until = nowMs() + CHANNEL_CACHE_MS, .campaigns = campaigns});
            this->tryDailyReward(search, stream, campaigns);
        },
        [this](const QString &error) {
            this->searchFailed(error);
        });
}

void BadgeFarmer::tryDailyReward(const std::shared_ptr<Search> &search,
                                 const FarmStream &stream,
                                 const QJsonArray &campaigns)
{
    const auto &badge = search->badge;
    const auto now = nowMs();
    const auto progress = findDailyReward(badge.key, campaigns, now);
    if (!progress)
    {
        this->tryStream(search);
        return;
    }
    if (progress->finished)
    {
        this->nextAccount_ = 0;
        this->defer(10 * MINUTE_MS,
                    u"Waiting for Twitch to give you "_s % badge.title);
        this->finish(true);
        return;
    }
    // This applies to the account, so other channels don't help.
    const auto opensAt =
        farmOpensAt(*progress, this->doneWindows_.value(badge.key), now);
    if (opensAt > 0)
    {
        this->defer(opensAt - now, badge.title % u" continues "_s %
                                       timeText(opensAt));
        this->finish(true);
        return;
    }
    this->selectTrack(*progress, stream);
}

void BadgeFarmer::selectTrack(const FarmProgress &progress,
                              const FarmStream &stream)
{
    const auto track = progress.track;
    const auto lane = progress.lane;
    if (track.isEmpty() || lane.isEmpty())
    {
        this->startStream(stream);
        return;
    }

    const auto failed = [this](const QString &error) {
        this->searchFailed(error);
    };
    this->gql(
        makeQuery(u"query BadgeFarmerTrack($tracks: [ID!]!) { "
                  "trackSelections(tracks: $tracks) { track lane } }"_s,
                  {{u"tracks"_s, QJsonArray{track}}}),
        true,
        [this, track, lane, stream, failed](const QJsonObject &data) {
            QString selected;
            for (const auto &selection : data["trackSelections"_L1].toArray())
            {
                if (selection["track"_L1].toString() == track)
                {
                    selected = selection["lane"_L1].toString();
                }
            }
            if (selected == lane)
            {
                this->lanes_.insert(track, lane);
                this->startStream(stream);
                return;
            }
            if (this->lanes_.contains(track) &&
                this->lanes_.value(track) != selected)
            {
                // Picked on Twitch in the meantime. Don't fight over it.
                this->defer(60 * MINUTE_MS,
                            u"Another badge of this event is selected on "
                            "Twitch"_s);
                this->finish(true);
                return;
            }

            const QJsonObject input{{u"track"_s, track}, {u"lane"_s, lane}};
            this->gql(
                makeQuery(u"mutation BadgeFarmerSelectTrack($input: "
                          "SetTrackSelectionInput!) { setTrackSelection(input: "
                          "$input) { error } }"_s,
                          {{u"input"_s, input}}),
                true,
                [this, track, lane, stream, failed](const QJsonObject &data) {
                    const auto result = data["setTrackSelection"_L1];
                    if (!result.isObject() || !result["error"_L1].isNull())
                    {
                        failed(u"Twitch didn't accept the badge selection"_s);
                        return;
                    }
                    this->lanes_.insert(track, lane);
                    this->startStream(stream);
                },
                failed);
        },
        failed);
}

void BadgeFarmer::startStream(const FarmStream &stream)
{
    if (!this->active_)
    {
        this->finish(true);
        return;
    }
    this->active_->stream = stream;
    this->active_->playlist.clear();
    this->active_->lastWatched = 0;
    this->active_->uncountedMs = 0;
    this->watch();
}

void BadgeFarmer::searchFailed(const QString &error)
{
    qCWarning(chatterinoTwitch) << "Badge farmer: no stream found:" << error;
    if (this->active_)
    {
        auto &attempt = this->attempts_[this->active_->key];
        ++attempt.failures;
        this->defer(std::min(attempt.failures, 15) * MINUTE_MS,
                    u"Couldn't ask Twitch for streams: "_s % error);
    }
    this->finish(true);
}

void BadgeFarmer::watch()
{
    if (!this->active_ || !this->active_->stream)
    {
        this->finish(false);
        return;
    }
    this->begin();
    if (!this->active_->playlist.isEmpty())
    {
        this->loadSegments();
        return;
    }

    this->gql(
        makePersistedQuery(
            u"PlaybackAccessToken"_s,
            u"ed230aa1e33e07eebb8928504583da78a5173989fadfb1ac94be06a04f3cdbe9"_s,
            {
                {u"isLive"_s, true},
                {u"login"_s, this->active_->stream->login},
                {u"isVod"_s, false},
                {u"vodID"_s, QString{}},
                {u"playerType"_s, u"site"_s},
                {u"platform"_s, u"web"_s},
            }),
        true,
        [this](const QJsonObject &data) {
            const auto access = data["streamPlaybackAccessToken"_L1];
            this->openPlaylist(access["signature"_L1].toString(),
                               access["value"_L1].toString());
        },
        [this](const QString &error) {
            this->watchFailed(error);
        });
}

void BadgeFarmer::openPlaylist(const QString &signature, const QString &token)
{
    if (signature.isEmpty() || token.isEmpty() || !this->active_ ||
        !this->active_->stream)
    {
        this->watchFailed(u"no playback token"_s);
        return;
    }

    // The token is JSON, so everything has to be encoded.
    QUrl url(u"https://usher.ttvnw.net/api/channel/hls/%1.m3u8"_s.arg(
        this->active_->stream->login));
    const QList<std::pair<QString, QString>> parameters{
        {u"sig"_s, signature},
        {u"token"_s, token},
        {u"allow_source"_s, u"true"_s},
        {u"allow_audio_only"_s, u"false"_s},
        {u"platform"_s, u"web"_s},
        {u"supported_codecs"_s, u"h264"_s},
    };
    QStringList query;
    for (const auto &[name, value] : parameters)
    {
        query.append(name % u'=' %
                     QString::fromLatin1(QUrl::toPercentEncoding(value)));
    }
    url.setQuery(query.join(u'&'), QUrl::StrictMode);

    this->getPlaylist(
        url,
        [this, url](const QString &playlist) {
            const auto variant = farmVariant(playlist, url);
            if (!this->active_ || variant.isEmpty())
            {
                this->watchFailed(u"no video"_s);
                return;
            }
            this->active_->playlist = variant;
            this->loadSegments();
        },
        [this](const QString &error) {
            this->watchFailed(error);
        });
}

void BadgeFarmer::loadSegments()
{
    const auto url = this->active_->playlist;
    this->getPlaylist(
        url,
        [this, url](const QString &playlist) {
            const auto segments = farmSegments(playlist, url);
            if (segments.empty())
            {
                this->watchFailed(u"the stream ended"_s);
                return;
            }

            // Asking for the segments counts as watching. There's no need to
            // download the video.
            struct Pending {
                size_t left = 0;
                bool loaded = false;
            };
            const auto pending = std::make_shared<Pending>();
            pending->left = segments.size();
            const auto done = this->guard(
                std::function<void(bool)>([this, pending](bool loaded) {
                    pending->loaded = pending->loaded || loaded;
                    if (--pending->left > 0)
                    {
                        return;
                    }
                    if (pending->loaded)
                    {
                        this->watched();
                    }
                    else
                    {
                        this->watchFailed(u"the video didn't load"_s);
                    }
                }));
            for (const auto &segment : segments)
            {
                QNetworkRequest request(segment);
                request.setRawHeader("User-Agent", USER_AGENT);
                request.setTransferTimeout(REQUEST_TIMEOUT_MS);
                request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                                     QNetworkRequest::ManualRedirectPolicy);
                auto *reply = this->network_.head(request);
                QObject::connect(reply, &QNetworkReply::finished, this,
                                 [reply, done] {
                                     reply->deleteLater();
                                     done(reply->error() ==
                                          QNetworkReply::NoError);
                                 });
            }
        },
        [this](const QString &error) {
            this->watchFailed(error);
        });
}

void BadgeFarmer::watched()
{
    const auto now = nowMs();
    const auto *item =
        this->active_ ? this->find(this->active_->key) : nullptr;
    if (item == nullptr || !this->active_->stream)
    {
        this->finish(false);
        return;
    }

    auto &active = *this->active_;
    auto &attempt = this->attempts_[active.key];
    attempt.failures = 0;
    attempt.note.clear();

    const auto elapsed = now - active.lastWatched;
    // Only count while the progress is known to be up to date.
    if (active.lastWatched > 0 && elapsed < 2 * qint64{WATCH_INTERVAL_MS} &&
        now - this->accountLoadedAt_ < 2 * MINUTE_MS)
    {
        active.uncountedMs += elapsed;
    }
    active.lastWatched = now;

    if (active.uncountedMs >= STALL_LIMIT_MS)
    {
        this->skippedChannels_.insert(active.stream->channelId,
                                      now + (30 * MINUTE_MS));
        active.stream.reset();
        active.uncountedMs = 0;
        ++attempt.stalls;
        if (attempt.stalls >= MAX_FAILURES)
        {
            attempt.stalls = 0;
            this->defer(60 * MINUTE_MS,
                        u"Twitch isn't counting minutes for "_s %
                            item->badge.title);
        }
        this->finish(false);
        return;
    }

    this->setStatus(u"Watching %1 for %2"_s.arg(active.stream->login,
                                                item->badge.title));
    this->finish(false);
}

void BadgeFarmer::watchFailed(const QString &error)
{
    qCWarning(chatterinoTwitch) << "Badge farmer: can't watch:" << error;
    if (this->active_)
    {
        auto &attempt = this->attempts_[this->active_->key];
        if (this->active_->stream)
        {
            this->skippedChannels_.insert(this->active_->stream->channelId,
                                          nowMs() + (10 * MINUTE_MS));
        }
        this->active_->stream.reset();
        this->active_->playlist.clear();
        if (++attempt.failures >= MAX_FAILURES)
        {
            attempt.failures = 0;
            this->defer(15 * MINUTE_MS,
                        u"Couldn't watch a stream: "_s % error);
        }
    }
    // The next stream is picked by the timer.
    this->finish(false);
}

void BadgeFarmer::defer(qint64 ms, const QString &note)
{
    if (!this->active_)
    {
        return;
    }
    auto &attempt = this->attempts_[this->active_->key];
    attempt.deferUntil = nowMs() + ms;
    attempt.note = note;
    this->active_.reset();
}

bool BadgeFarmer::isWanted(const FarmBadge &badge) const
{
    const auto selected = getSettings()->satorinoBadgeFarmerBadges.getValue();
    if (selected.isEmpty() || selected.contains(badge.key))
    {
        return true;
    }
    // Staying on is meant for badges that are released later.
    return !getSettings()->satorinoBadgeFarmerStopWhenDone &&
           badge.startsAt >
               getSettings()->satorinoBadgeFarmerSince.getValue().toLongLong();
}

const BadgeFarmer::Item *BadgeFarmer::find(const QString &key) const
{
    const auto it =
        std::ranges::find_if(this->items_, [&](const Item &item) {
            return item.badge.key == key;
        });
    return it == this->items_.end() ? nullptr : &*it;
}

void BadgeFarmer::setStatus(const QString &status)
{
    this->status_ = status;
}

}  // namespace chatterino::satorino

// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/redeems/SatorinoAutoRedeem.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchAccountManager.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/Settings.hpp"
#include "util/RedeemAuto.hpp"
#include "util/RedeemData.hpp"

#include <QDateTime>
#include <QPointer>

#include <algorithm>

namespace chatterino::satorino {

#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS

namespace {

constexpr int TICK_MS = 1'000;
constexpr qint64 LIVE_POLL_MS = 60'000;
constexpr qint64 OFFLINE_POLL_MS = 10 * 60'000;
constexpr qint64 AUTH_RETRY_MS = 5 * 60'000;
constexpr qint64 LIMIT_RETRY_MS = 30 * 60'000;
constexpr qint64 NEXT_REWARD_MS = 2'000;
constexpr int MAX_FAILURES = 3;

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

}  // namespace

AutoRedeemController::AutoRedeemController(QObject *parent)
    : QObject(parent)
{
    this->timer_.setInterval(TICK_MS);
    QObject::connect(&this->timer_, &QTimer::timeout, this,
                     &AutoRedeemController::tick);

    getSettings()->satorinoRedeemsEnableAuto.connect(
        [this] {
            this->reset();
        },
        this->connections_, false);
    getSettings()->satorinoRedeemsState.connect(
        [this] {
            this->reload();
        },
        this->connections_, false);
    this->accountConnection_ =
        getApp()->getAccounts()->twitch.currentUserChanged.connect([this] {
            this->reset();
        });
    this->reset();
}

void AutoRedeemController::reset()
{
    assertInGuiThread();

    ++this->generation_;
    this->states_.clear();
    this->starred_.clear();
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    this->userId_ = account->isAnon() ? QString{} : account->getUserId();
    this->reload();
}

void AutoRedeemController::reload()
{
    QMap<QString, QStringList> starred;
    if (getSettings()->satorinoRedeemsEnableAuto && !this->userId_.isEmpty())
    {
        starred = RedeemData::fromJson(getSettings()->satorinoRedeemsState,
                                       QDateTime::currentDateTime())
                      .autoRedeems(this->userId_);
    }
    for (auto it = starred.begin(); it != starred.end(); ++it)
    {
        if (this->starred_.value(it.key()) != it.value())
        {
            this->states_[it.key()].nextCheck = 0;
        }
    }
    this->starred_ = std::move(starred);

    if (this->starred_.isEmpty())
    {
        this->timer_.stop();
    }
    else if (!this->timer_.isActive())
    {
        this->timer_.start();
    }
}

void AutoRedeemController::tick()
{
    if (isAppAboutToQuit())
    {
        this->timer_.stop();
        return;
    }

    for (const auto &roomId : this->starred_.keys())
    {
        const auto channel = std::dynamic_pointer_cast<TwitchChannel>(
            getApp()->getTwitch()->getChannelOrEmptyByID(roomId));
        if (!channel)
        {
            continue;  // not open
        }
        auto &state = this->states_[roomId];
        if (state.live != channel->isLive())
        {
            // Limits per stream start over.
            state.live = channel->isLive();
            state.nextCheck = 0;
            state.failures.clear();
            state.notBefore.clear();
        }
        if (!state.busy && nowMs() >= state.nextCheck)
        {
            this->check(channel);
        }
    }
}

void AutoRedeemController::check(const std::shared_ptr<TwitchChannel> &channel)
{
    const auto roomId = channel->roomId();
    auto &state = this->states_[roomId];

    QString authError;
    const auto auth = MoltorinoAuth::resolveCurrentUserToken(&authError);
    if (!auth.hasToken() ||
        (!auth.userId.isEmpty() && auth.userId != this->userId_))
    {
        state.nextCheck = nowMs() + AUTH_RETRY_MS;
        if (!state.warned)
        {
            state.warned = true;
            channel->addSystemMessage(
                authError.isEmpty()
                    ? MoltorinoAuth::authRequiredMessage("auto redeeming")
                    : authError);
        }
        return;
    }

    state.busy = true;
    const QPointer<AutoRedeemController> self(this);
    const std::weak_ptr<Channel> weak = channel->weak_from_this();
    const auto generation = this->generation_;
    TwitchGql::getChannelPointRewards(
        channel->getName(), auth.token,
        [self, weak, generation, roomId,
         token = auth.token](const GqlChannelPointRewards &rewards) {
            if (!self || self->generation_ != generation)
            {
                return;
            }
            self->states_[roomId].busy = false;
            if (const auto channel =
                    std::dynamic_pointer_cast<TwitchChannel>(weak.lock()))
            {
                self->handleRewards(channel, rewards, token);
            }
        },
        [self, generation, roomId](const QString & /*error*/) {
            if (self && self->generation_ == generation)
            {
                auto &state = self->states_[roomId];
                state.busy = false;
                state.nextCheck = nowMs() + LIVE_POLL_MS;
            }
        });
}

void AutoRedeemController::handleRewards(
    const std::shared_ptr<TwitchChannel> &channel,
    const GqlChannelPointRewards &rewards, const QString &token)
{
    if (rewards.balance >= 0)
    {
        channel->setChannelPointBalance(rewards.balance);
    }

    const auto roomId = channel->roomId();
    const auto now = QDateTime::currentDateTimeUtc();
    const auto starred = this->starred_.value(roomId);
    qint64 wait = channel->isLive() ? LIVE_POLL_MS : OFFLINE_POLL_MS;

    for (const auto &rewardId : starred)
    {
        const auto reward = std::ranges::find(rewards.rewards, rewardId,
                                              &GqlChannelPointReward::id);
        if (reward == rewards.rewards.end())
        {
            // Offline or partial answers don't mean that it was deleted.
            if (rewards.completeSnapshot && channel->isLive())
            {
                this->setStar(roomId, rewardId, false);
                channel->addSystemMessage("Auto redeem is off for a reward "
                                          "that no longer exists.");
            }
            continue;
        }

        const auto notBefore = this->states_[roomId].notBefore.value(rewardId) -
                               now.toMSecsSinceEpoch();
        if (notBefore > 0)
        {
            wait = std::min(wait, notBefore);
            continue;
        }

        const auto decision =
            decideAutoRedeem(*reward, rewards.balance,
                             channel->hasUnlimitedChannelPoints(), now);
        switch (decision.action)
        {
            case AutoRedeemAction::Redeem:
                // Others follow after this one, with fresh data.
                this->redeem(channel,
                             rewards.channelId.isEmpty() ? roomId
                                                         : rewards.channelId,
                             *reward, token);
                return;
            case AutoRedeemAction::Wait:
                if (decision.waitMs > 0)
                {
                    wait = std::min(wait, decision.waitMs);
                }
                break;
            case AutoRedeemAction::Stop:
                this->setStar(roomId, rewardId, false);
                channel->addSystemMessage(
                    QString("Auto redeem is off for %1: it now needs a message "
                            "or a choice.")
                        .arg(reward->title));
                break;
        }
    }

    this->states_[roomId].nextCheck =
        nowMs() + std::max<qint64>(wait, TICK_MS);
}

void AutoRedeemController::redeem(const std::shared_ptr<TwitchChannel> &channel,
                                  const QString &channelId,
                                  const GqlChannelPointReward &reward,
                                  const QString &token)
{
    const auto roomId = channel->roomId();
    this->states_[roomId].busy = true;
    if (autoRedeemsOnce(reward))
    {
        // Off before asking, so that a crash or a lost answer can't lead to a
        // second redemption.
        this->setStar(roomId, reward.id, false);
    }

    const QPointer<AutoRedeemController> self(this);
    const std::weak_ptr<Channel> weak = channel->weak_from_this();
    const auto generation = this->generation_;
    TwitchGql::redeemCustomReward(
        channelId, reward, {}, token,
        [self, weak, generation, roomId,
         reward](const GqlChannelPointRedeemResult &result) {
            const auto channel =
                std::dynamic_pointer_cast<TwitchChannel>(weak.lock());
            if (channel)
            {
                channel->addSystemMessage(
                    autoRedeemsOnce(reward)
                        ? QString("Auto redeemed %1. It has no cooldown, so "
                                  "auto redeem is off for it again.")
                              .arg(reward.title)
                        : QString("Auto redeemed %1.").arg(reward.title));
            }
            if (!self || self->generation_ != generation)
            {
                return;
            }
            if (channel && result.balance >= 0)
            {
                channel->setChannelPointBalance(result.balance);
            }
            auto &state = self->states_[roomId];
            state.busy = false;
            state.failures.remove(reward.id);
            state.notBefore.insert(
                reward.id,
                nowMs() + (qint64{1'000} * reward.globalCooldownSeconds));
            state.nextCheck = nowMs() + NEXT_REWARD_MS;
        },
        [self, weak, generation, roomId, reward](const QString &error) {
            if (!self || self->generation_ != generation)
            {
                return;
            }
            self->states_[roomId].busy = false;
            if (const auto channel =
                    std::dynamic_pointer_cast<TwitchChannel>(weak.lock()))
            {
                self->handleRedeemError(channel, reward, error);
            }
        });
}

void AutoRedeemController::handleRedeemError(
    const std::shared_ptr<TwitchChannel> &channel,
    const GqlChannelPointReward &reward, const QString &error)
{
    const auto roomId = channel->roomId();
    auto &state = this->states_[roomId];
    const auto now = nowMs();
    const auto message =
        MoltorinoAuth::normalizeAuthError("auto redeeming", error);

    if (autoRedeemsOnce(reward) && autoRedeemUnconfirmed(error))
    {
        state.nextCheck = now + NEXT_REWARD_MS;
        channel->addSystemMessage(
            QString("Couldn't confirm if %1 was redeemed, so auto redeem is "
                    "off for it. Check your points before turning it back on.")
                .arg(reward.title));
        return;
    }

    if (message != error)
    {
        // Every reward would fail until the login is fixed.
        state.nextCheck = now + LIMIT_RETRY_MS;
        if (!state.warned)
        {
            state.warned = true;
            channel->addSystemMessage(message);
        }
    }
    else if (autoRedeemLimitReached(error) || !channel->isLive())
    {
        // Not a problem with the reward; going live starts over.
        state.notBefore.insert(reward.id, now + LIMIT_RETRY_MS);
        state.nextCheck = now + NEXT_REWARD_MS;
    }
    else
    {
        const auto failures = ++state.failures[reward.id];
        state.nextCheck = now + NEXT_REWARD_MS;
        if (failures >= MAX_FAILURES)
        {
            state.failures.remove(reward.id);
            this->setStar(roomId, reward.id, false);
            channel->addSystemMessage(
                QString("Auto redeem is off for %1 after %2 failed tries: %3")
                    .arg(reward.title)
                    .arg(failures)
                    .arg(message));
            return;
        }
        state.notBefore.insert(reward.id, now + (failures * LIVE_POLL_MS));
    }

    if (autoRedeemsOnce(reward))
    {
        // Twitch refused, so nothing was spent. Keep trying, but not right
        // away: changing the star asks for an immediate check.
        const auto nextCheck = state.nextCheck;
        this->setStar(roomId, reward.id, true);
        this->states_[roomId].nextCheck = nextCheck;
    }
}

void AutoRedeemController::setStar(const QString &roomId,
                                   const QString &rewardId, bool on)
{
    const auto now = QDateTime::currentDateTime();
    auto data =
        RedeemData::fromJson(getSettings()->satorinoRedeemsState, now);
    data.setAutoRedeemed(roomId, rewardId, this->userId_, on, now);
    getSettings()->satorinoRedeemsState = data.toJson();
}

#else

AutoRedeemController::AutoRedeemController(QObject *parent)
    : QObject(parent)
{
}

#endif

}  // namespace chatterino::satorino

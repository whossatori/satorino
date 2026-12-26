// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "util/RedeemAuto.hpp"

#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS

namespace chatterino::satorino {

namespace {

// Twitch may need a moment to make the reward available again.
constexpr qint64 COOLDOWN_GRACE_MS = 250;
constexpr qint64 EXPIRED_RETRY_MS = 5'000;
constexpr qint64 EXPIRED_RETRY_WINDOW_MS = 60'000;

}  // namespace

bool autoRedeemSupported(const GqlChannelPointReward &reward)
{
    return !reward.isAutomatic && !reward.isUserInputRequired &&
           !reward.id.isEmpty() && reward.id.size() <= 128 && reward.cost > 0 &&
           reward.pricingType.compare("POINTS", Qt::CaseInsensitive) == 0;
}

bool autoRedeemsOnce(const GqlChannelPointReward &reward)
{
    return reward.globalCooldownSeconds <= 0;
}

AutoRedeemDecision decideAutoRedeem(const GqlChannelPointReward &reward,
                                    qint64 balance, bool unlimitedPoints,
                                    const QDateTime &now)
{
    using enum AutoRedeemAction;

    if (!autoRedeemSupported(reward))
    {
        return {.action = Stop};
    }
    if (reward.isCached)
    {
        return {.action = Wait};
    }

    const bool hasExpiry = reward.cooldownExpiresAt.isValid();
    const auto remaining =
        hasExpiry ? now.msecsTo(reward.cooldownExpiresAt) : qint64{0};
    if (remaining > 0)
    {
        return {.action = Wait, .waitMs = remaining + COOLDOWN_GRACE_MS};
    }
    if (!reward.isEnabled || reward.isPaused || !reward.isInStock)
    {
        const bool justExpired =
            hasExpiry && remaining > -EXPIRED_RETRY_WINDOW_MS;
        return {.action = Wait, .waitMs = justExpired ? EXPIRED_RETRY_MS : 0};
    }
    if (!unlimitedPoints && balance < reward.cost)
    {
        return {.action = Wait};
    }
    return {.action = Redeem};
}

bool autoRedeemUnconfirmed(const QString &error)
{
    // Twitch's own answers start with "Twitch API Error".
    return !error.startsWith("Twitch API Error", Qt::CaseInsensitive);
}

bool autoRedeemLimitReached(const QString &error)
{
    return error.contains("MAX_PER", Qt::CaseInsensitive);
}

}  // namespace chatterino::satorino

#endif

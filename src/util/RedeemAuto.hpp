// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/TwitchGql.hpp"

#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS

#    include <QDateTime>
#    include <QString>

namespace chatterino::satorino {

enum class AutoRedeemAction {
    Redeem,
    Wait,
    /// The reward can't be redeemed automatically (anymore).
    Stop,
};

struct AutoRedeemDecision {
    AutoRedeemAction action = AutoRedeemAction::Wait;
    /// How long to wait, or 0 if that's unknown.
    qint64 waitMs = 0;

    bool operator==(const AutoRedeemDecision &other) const = default;
};

/// Custom rewards bought with points that don't need any input.
bool autoRedeemSupported(const GqlChannelPointReward &reward);

/// Without a cooldown a reward would be available again right away, so it's
/// only redeemed once.
bool autoRedeemsOnce(const GqlChannelPointReward &reward);

/// Decides from a fresh (not cached) reward. A negative `balance` is unknown.
AutoRedeemDecision decideAutoRedeem(const GqlChannelPointReward &reward,
                                    qint64 balance, bool unlimitedPoints,
                                    const QDateTime &now);

/// Whether a failed redemption might have gone through regardless.
bool autoRedeemUnconfirmed(const QString &error);

/// Whether Twitch refused because a redemption limit was reached.
bool autoRedeemLimitReached(const QString &error);

}  // namespace chatterino::satorino

#endif

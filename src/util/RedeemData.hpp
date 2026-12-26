// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/TwitchGql.hpp"
#include "util/RedeemPin.hpp"  // satorino: shared validated channel identity

#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS

#    include <QDateTime>
#    include <QMap>
#    include <QStringList>

namespace chatterino::satorino {

// Per-user display preferences; no platform permissions are granted here.
struct RedeemOptions {
    bool showDisabled = false;
    bool showPaused = false;
    bool showOfflineStream = false;
    bool hideCooldown = false;
    bool enablePinning = true;
};

// Closest rule using the existing catalog fields, not a website/API guarantee.
bool redeemVisible(const GqlChannelPointReward &reward, bool live,
                   const RedeemOptions &options = {});

QString redeemPinId(const GqlChannelPointReward &reward);

struct CachedRedeem {
    GqlChannelPointReward reward;
    QDateTime lastSeen;
};

struct ChannelRedeems {
    QStringList pins;
    // Reward ID to the Twitch user ID that turned auto redeem on.
    QMap<QString, QString> autoRedeems;
    QVector<CachedRedeem> cache;
    QDateTime lastUsed;
};

// Local presentation/preferences only. No network or redemption operations.
class RedeemData
{
public:
    static constexpr int MAX_CHANNELS = 32;
    static constexpr int MAX_REWARDS = 128;
    static constexpr int CACHE_DAYS = 30;
    static constexpr int MAX_AUTO_REDEEMS = 32;

    static RedeemData fromJson(const QString &json, const QDateTime &now);
    QString toJson() const;
    bool isPinned(const QString &channelId, const QString &rewardId) const;
    void setPinned(const QString &channelId, const QString &rewardId,
                   bool pinned, const QDateTime &now);
    // Auto redeem spends points, so it only counts for the account it was
    // turned on with.
    bool isAutoRedeemed(const QString &channelId, const QString &rewardId,
                        const QString &userId) const;
    void setAutoRedeemed(const QString &channelId, const QString &rewardId,
                         const QString &userId, bool enabled,
                         const QDateTime &now);
    /// Reward IDs by channel ID
    QMap<QString, QStringList> autoRedeems(const QString &userId) const;
    QVector<GqlChannelPointReward> ordered(
        const QString &channelId, QVector<GqlChannelPointReward> rewards,
        bool enablePinning = true) const;
    QVector<GqlChannelPointReward> displayOrder(
        const QString &channelId, QVector<GqlChannelPointReward> rewards,
        bool enablePinning = true) const;
    QVector<GqlChannelPointReward> cached(const QString &channelId) const;
    QVector<GqlChannelPointReward> merge(
        const QString &channelId, const QVector<GqlChannelPointReward> &fresh,
        bool live, bool completeSnapshot, const QDateTime &now);

private:
    void trim(const QDateTime &now);
    QMap<QString, ChannelRedeems> channels_;
};

QString redeemAvailability(const GqlChannelPointReward &reward, bool live,
                           bool supported = true);

}  // namespace chatterino::satorino

#endif

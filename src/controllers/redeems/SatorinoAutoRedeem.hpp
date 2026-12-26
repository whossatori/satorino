// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/api/TwitchGql.hpp"

#include <boost/signals2/connection.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstdint>
#include <memory>

namespace chatterino {

class TwitchChannel;

namespace satorino {

/// Redeems starred channel point rewards in open channels once they're
/// available. Rewards without a cooldown are redeemed a single time.
///
/// Must only be used from the GUI thread.
class AutoRedeemController : public QObject
{
public:
    explicit AutoRedeemController(QObject *parent);

#if MOLTORINO_ENABLE_CHANNEL_POINT_REWARDS
private:
    struct ChannelState {
        /// A request is in flight. Only one runs per channel.
        bool busy = false;
        bool live = false;
        bool warned = false;
        qint64 nextCheck = 0;
        QHash<QString, int> failures;
        QHash<QString, qint64> notBefore;
    };

    void reset();
    void reload();
    void tick();
    void check(const std::shared_ptr<TwitchChannel> &channel);
    void handleRewards(const std::shared_ptr<TwitchChannel> &channel,
                       const GqlChannelPointRewards &rewards,
                       const QString &token);
    void redeem(const std::shared_ptr<TwitchChannel> &channel,
                const QString &channelId, const GqlChannelPointReward &reward,
                const QString &token);
    void handleRedeemError(const std::shared_ptr<TwitchChannel> &channel,
                           const GqlChannelPointReward &reward,
                           const QString &error);
    void setStar(const QString &roomId, const QString &rewardId, bool on);

    /// Starred rewards of the current user by channel ID
    QMap<QString, QStringList> starred_;
    QHash<QString, ChannelState> states_;
    QString userId_;
    /// Callbacks from before an account change are ignored
    std::uint64_t generation_ = 0;
    QTimer timer_;
    pajlada::Signals::SignalHolder connections_;
    boost::signals2::scoped_connection accountConnection_;
#endif
};

}  // namespace satorino
}  // namespace chatterino

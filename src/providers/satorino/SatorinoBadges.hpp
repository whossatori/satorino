// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Emote.hpp"
#include "providers/satorino/BadgeStream.hpp"

#include "util/SatorinoReload.hpp"  // satorino: manual reload completion

#include <QByteArray>
#include <QObject>
#include <QString>
#include <pajlada/signals/signalholder.hpp>

#include <optional>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace chatterino {

class NetworkResult;

namespace satorino {

using BadgeAssignments = std::unordered_map<QString, std::vector<EmotePtr>>;

std::optional<BadgeAssignments> parseBadgeFeed(const QByteArray &body);

}  // namespace satorino

class SatorinoBadges final : public QObject
{
public:
    void initialize();
    unsigned revision() const
    {
        return this->revision_;
    }
    void refresh();
    std::vector<EmotePtr> getBadges(const QString &twitchId) const;

private:
    void refreshLive();
    void requestFeed(bool legacy);
    void handleResponse(const NetworkResult &result, bool legacy);

    pajlada::Signals::SignalHolder connections_;
    unsigned revision_ = 0;
    satorino::BadgeStream stream_{[this] { this->refreshLive(); }};
    bool requestInFlight_ = false;
    std::vector<satorino::ReloadTicket> reloadTickets_;
    QByteArray etag_;
    mutable std::shared_mutex mutex_;
    satorino::BadgeAssignments users_;
};

}  // namespace chatterino

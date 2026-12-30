// SPDX-FileCopyrightText: 2026 seryxx
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Emote.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace chatterino {

/// Badges that Twitch users got in cyex deck. The API lists everyone who shows
/// one, so no user IDs are sent.
///
/// API: https://cyex.app/deck/docs/#badges-api
class CyexDeckBadges final : public QObject
{
public:
    /// `api` is only changed in tests
    explicit CyexDeckBadges(
        QString api = QStringLiteral("https://api.cyex.tv/v1/deck"));

    /// Loads the badges, and follows the settings
    void initialize();
    void refresh();

    /// The user's badges in display order. This can be called from any thread.
    std::vector<EmotePtr> getBadges(const QString &twitchId) const;

private:
    struct List {
        QString path;
        /// The answer has to have this list
        QString key;
        QJsonObject json;
        QByteArray etag;
    };

    void request(List &list);
    void rebuild();

    const QString api_;
    List catalog_;
    List holders_;

    QTimer refreshTimer_;
    pajlada::Signals::SignalHolder signalHolder_;

    /// Protects the badges below
    mutable std::shared_mutex mutex_;
    std::unordered_map<QString, std::vector<EmotePtr>> badges_;
};

}  // namespace chatterino

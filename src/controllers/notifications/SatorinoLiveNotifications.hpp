// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/SatorinoLive.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <deque>
#include <functional>

namespace chatterino {
struct HelixStream;
class NetworkResult;
}  // namespace chatterino

namespace chatterino::satorino {

class LiveNotifications : public QObject
{
public:
    LiveNotifications();
    bool isWatched(const QString &login) const;
    void setWatched(const QStringList &logins);
    void setSplit(const QObject *split, const QStringList &logins);
    void observe(const QString &login,
                 const std::optional<HelixStream> &stream);
    void test(std::function<void(QString)> result);

private:
    struct Pending {
        QString endpoint;
        QString ping;
        QJsonObject body;
        int retries = 0;
        bool test = false;
        std::function<void(QString)> result;
        QString login;
        LiveEvent event = LiveEvent::GoLive;
    };
    void sendEvent(LiveEvent event, const QString &name, const QString &body);
    void publishTitles();
    void enqueue(Pending item);
    void pump();
    void completed(const NetworkResult &result);
    void finish(const QString &message);

    void updateSelection();
    OpenChannels open_;
    QStringList manual_;
    pajlada::Signals::SignalHolder connections_;
    GoLiveTracker tracker_;
    QStringList watched_;
    QElapsedTimer clock_;
    QTimer timer_;
    QTimer titleTimer_;
    WebhookPacing pacing_;
    std::deque<Pending> queue_;
    bool active_ = false;
};

}  // namespace chatterino::satorino

// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/websockets/WebSocketPool.hpp"

#include <QTimer>

#include <functional>

namespace chatterino::satorino {

// Only the HTTPS feed can change assignments. The stream signals stale data.
class BadgeStream final
{
public:
    explicit BadgeStream(std::function<void()> reload);
    void setEnabled(bool enabled);
    void applied(const QByteArray &etag);
    QByteArray pending() const;

private:
    void connectSocket();
    void retrySocket();
    void announced(const QByteArray &etag);

    WebSocketPool pool_{QStringLiteral("SatoBadges")};
    WebSocketHandle socket_;
    QTimer reconnect_;
    QTimer refresh_;
    QByteArray wanted_;
    QByteArray applied_;
    int retryMs_ = 2000;
    int refreshMs_ = 5000;
    bool enabled_ = false;
    // Expire callbacks queued by an old connection on the GUI thread.
    struct Session {};
    std::shared_ptr<Session> session_;
};

}  // namespace chatterino::satorino

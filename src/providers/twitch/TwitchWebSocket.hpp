// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/websockets/WebSocketPool.hpp"

#include <QAbstractSocket>
#include <QByteArray>
#include <QUrl>

#include <memory>

namespace chatterino::satorino {

/// Connects to Twitch chat through a WebSocket.
///
/// Communi only knows `QAbstractSocket`s, so this looks like one. It replaces
/// the socket of an IrcConnection, and everything else (login, joins, pings and
/// reconnects) works like it does on a regular connection.
///
/// Every write has to contain whole lines, because each one is sent as its own
/// WebSocket message. Communi writes one line at a time.
class TwitchWebSocket final : public QAbstractSocket
{
    Q_OBJECT

public:
    static constexpr const char *HOST = "irc-ws.chat.twitch.tv";
    static constexpr quint16 PORT = 443;

    /// @param pool Has to be kept alive by somebody else. Without it,
    ///             connecting fails.
    /// @param url Scheme and path to use, the host and port are replaced by
    ///            the ones from #connectToHost.
    explicit TwitchWebSocket(std::weak_ptr<WebSocketPool> pool,
                             QObject *parent = nullptr,
                             QUrl url = QUrl(QStringLiteral("wss:///")));
    ~TwitchWebSocket() override;

    TwitchWebSocket(const TwitchWebSocket &) = delete;
    TwitchWebSocket(TwitchWebSocket &&) = delete;
    TwitchWebSocket &operator=(const TwitchWebSocket &) = delete;
    TwitchWebSocket &operator=(TwitchWebSocket &&) = delete;

    void connectToHost(const QString &hostName, quint16 port,
                       OpenMode mode = ReadWrite,
                       NetworkLayerProtocol protocol = AnyIPProtocol) override;
    void disconnectFromHost() override;
    void close() override;

    qint64 bytesAvailable() const override;
    qint64 bytesToWrite() const override;

protected:
    qint64 readData(char *data, qint64 maxSize) override;
    qint64 writeData(const char *data, qint64 size) override;

private:
    class Listener;
    /// Identifies one connection attempt. Events of older ones are ignored.
    struct Session {
    };

    void onOpened();
    void onData(const QByteArray &data);
    void onLost();

    void finish();

    std::weak_ptr<WebSocketPool> pool_;
    QUrl url_;
    std::shared_ptr<Session> session_;
    WebSocketHandle handle_;
    QByteArray received_;
};

}  // namespace chatterino::satorino

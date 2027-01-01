// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/TwitchWebSocket.hpp"

#include "mocks/BaseApplication.hpp"
#include "Test.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>

#include <functional>
#include <memory>

using namespace chatterino;
using satorino::TwitchWebSocket;

namespace {

bool waitUntil(const std::function<bool()> &done, int timeoutMs = 3000)
{
    const QDeadlineTimer deadline(timeoutMs);
    while (!done())
    {
        if (deadline.hasExpired())
        {
            return false;
        }
        QCoreApplication::processEvents(
            QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
    }
    return true;
}

/// A socket for the echo server of the tests, which counts its signals.
struct Client {
    explicit Client(const std::shared_ptr<WebSocketPool> &pool)
        : socket(pool, nullptr, QUrl("ws:///echo"))
    {
        QObject::connect(&this->socket, &QAbstractSocket::connected, [this] {
            ++this->connected;
        });
        QObject::connect(&this->socket, &QAbstractSocket::disconnected, [this] {
            ++this->disconnected;
        });
        QObject::connect(&this->socket, &QAbstractSocket::errorOccurred,
                         [this] {
                             ++this->errors;
                         });
        QObject::connect(&this->socket, &QIODevice::readyRead, [this] {
            this->received += this->socket.readAll();
        });
    }

    int connected = 0;
    int disconnected = 0;
    int errors = 0;
    QByteArray received;
    TwitchWebSocket socket;
};

}  // namespace

TEST(TwitchWebSocket, SendsAndReceives)
{
    mock::BaseApplication app;
    auto pool = std::make_shared<WebSocketPool>();
    Client client(pool);

    client.socket.connectToHost("127.0.0.1", 9052);
    ASSERT_EQ(client.socket.state(), QAbstractSocket::ConnectingState);
    // Sent once it's connected
    ASSERT_EQ(client.socket.write("first\r\n"), 7);
    ASSERT_TRUE(waitUntil([&] {
        return client.received == "first\r\n";
    }));
    ASSERT_EQ(client.connected, 1);
    ASSERT_EQ(client.socket.state(), QAbstractSocket::ConnectedState);

    // More than one chunk of `readAll`. The server closes the connection if a
    // message is larger than 32 KiB.
    const QByteArray big(30'000, 'a');
    client.received.clear();
    ASSERT_EQ(client.socket.write(big), big.size());
    ASSERT_TRUE(waitUntil([&] {
        return client.received == big;
    }));
    ASSERT_EQ(client.socket.bytesAvailable(), 0);

    // What Communi does to close a connection
    client.socket.abort();
    client.socket.disconnectFromHost();
    ASSERT_EQ(client.socket.state(), QAbstractSocket::UnconnectedState);
    ASSERT_EQ(client.disconnected, 1);
    ASSERT_EQ(client.errors, 0);

    // The same socket is used to reconnect
    client.received.clear();
    client.socket.connectToHost("127.0.0.1", 9052);
    client.socket.write("again");
    ASSERT_TRUE(waitUntil([&] {
        return client.received == "again";
    }));
    ASSERT_EQ(client.connected, 2);
    ASSERT_EQ(client.disconnected, 1);
    ASSERT_EQ(client.errors, 0);
}

TEST(TwitchWebSocket, ServerCloses)
{
    mock::BaseApplication app;
    auto pool = std::make_shared<WebSocketPool>();
    Client client(pool);

    client.socket.connectToHost("127.0.0.1", 9052);
    client.socket.write("/CLOSE");
    ASSERT_TRUE(waitUntil([&] {
        return client.disconnected == 1;
    }));
    ASSERT_EQ(client.errors, 1);
    ASSERT_EQ(client.socket.error(), QAbstractSocket::RemoteHostClosedError);
    ASSERT_EQ(client.socket.state(), QAbstractSocket::UnconnectedState);
}

TEST(TwitchWebSocket, IgnoresClosedConnections)
{
    mock::BaseApplication app;
    auto pool = std::make_shared<WebSocketPool>();
    Client client(pool);

    client.socket.connectToHost("127.0.0.1", 9052);
    client.socket.write("old");
    client.socket.abort();
    ASSERT_EQ(client.socket.state(), QAbstractSocket::UnconnectedState);

    client.socket.connectToHost("127.0.0.1", 9052);
    client.socket.write("new");
    ASSERT_TRUE(waitUntil([&] {
        return !client.received.isEmpty();
    }));
    ASSERT_EQ(client.received, "new");
    ASSERT_EQ(client.connected, 1);
    ASSERT_EQ(client.disconnected, 0);
    ASSERT_EQ(client.errors, 0);
}

TEST(TwitchWebSocket, FailsWithoutPool)
{
    mock::BaseApplication app;
    Client client(nullptr);

    client.socket.connectToHost("127.0.0.1", 9052);
    ASSERT_TRUE(waitUntil([&] {
        return client.errors == 1;
    }));
    ASSERT_EQ(client.socket.state(), QAbstractSocket::UnconnectedState);
    ASSERT_EQ(client.connected, 0);
    ASSERT_EQ(client.disconnected, 0);
}

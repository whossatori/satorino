// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/TwitchWebSocket.hpp"

#include "common/QLogging.hpp"
#include "debug/AssertInGuiThread.hpp"

#include <QMetaObject>
#include <QScopedPointer>

#include <algorithm>
#include <functional>
#include <tuple>
#include <utility>

namespace chatterino::satorino {

/// Forwards events from the thread of the WebSocket to the GUI thread.
class TwitchWebSocket::Listener final : public WebSocketListener
{
public:
    Listener(TwitchWebSocket *socket, std::weak_ptr<Session> session)
        : socket_(socket)
        , session_(std::move(session))
    {
    }

    ~Listener() override
    {
        // Every way a connection can end destroys its listener, even if it
        // couldn't be created.
        this->post([](TwitchWebSocket &socket) {
            socket.onLost();
        });
    }

    Listener(const Listener &) = delete;
    Listener(Listener &&) = delete;
    Listener &operator=(const Listener &) = delete;
    Listener &operator=(Listener &&) = delete;

    void onOpen() override
    {
        this->post([](TwitchWebSocket &socket) {
            socket.onOpened();
        });
    }

    void onTextMessage(QByteArray data) override
    {
        this->post([data = std::move(data)](TwitchWebSocket &socket) {
            socket.onData(data);
        });
    }

    void onBinaryMessage(QByteArray data) override
    {
        this->onTextMessage(std::move(data));
    }

    void onClose(std::unique_ptr<WebSocketListener> /*self*/) override
    {
        // reported by the destructor
    }

private:
    void post(std::function<void(TwitchWebSocket &)> fn)
    {
        QMetaObject::invokeMethod(
            this->dispatcher_.data(),
            [socket = this->socket_, session = this->session_,
             fn = std::move(fn)] {
                // Sessions end in the GUI thread, at the latest when the socket
                // is destroyed.
                if (!session.expired())
                {
                    fn(*socket);
                }
            },
            Qt::QueuedConnection);
    }

    // Constructed in the GUI thread, see BadgeStream
    QScopedPointer<QObject, QScopedPointerDeleteLater> dispatcher_{new QObject};
    TwitchWebSocket *socket_;
    std::weak_ptr<Session> session_;
};

TwitchWebSocket::TwitchWebSocket(std::weak_ptr<WebSocketPool> pool,
                                 QObject *parent, QUrl url)
    : QAbstractSocket(QAbstractSocket::TcpSocket, parent)
    , pool_(std::move(pool))
    , url_(std::move(url))
{
}

TwitchWebSocket::~TwitchWebSocket()
{
    this->session_.reset();
    this->handle_.close();
    // QAbstractSocket would try to close the connection it doesn't have.
    this->setSocketState(UnconnectedState);
}

void TwitchWebSocket::connectToHost(const QString &hostName, quint16 port,
                                    OpenMode /*mode*/,
                                    NetworkLayerProtocol /*protocol*/)
{
    assertInGuiThread();

    if (this->state() != UnconnectedState)
    {
        qCWarning(chatterinoIrc) << "WebSocket is already connected";
        return;
    }

    auto url = this->url_;
    url.setHost(hostName);
    url.setPort(port);

    this->received_.clear();
    // Unbuffered: `received_` is the buffer
    std::ignore = QIODevice::open(ReadWrite | Unbuffered);
    this->session_ = std::make_shared<Session>();

    this->setSocketState(ConnectingState);
    Q_EMIT this->stateChanged(ConnectingState);
    if (!this->session_)
    {
        return;  // closed by a slot
    }

    auto listener = std::make_unique<Listener>(this, this->session_);
    if (auto pool = this->pool_.lock())
    {
        this->handle_ = pool->createSocket(
            WebSocketOptions{.url = url, .headers = {}}, std::move(listener));
    }
}

void TwitchWebSocket::disconnectFromHost()
{
    this->finish();
}

void TwitchWebSocket::close()
{
    // also called by `abort`, which isn't virtual
    this->finish();
}

qint64 TwitchWebSocket::bytesAvailable() const
{
    return this->received_.size();
}

qint64 TwitchWebSocket::bytesToWrite() const
{
    return 0;
}

qint64 TwitchWebSocket::readData(char *data, qint64 maxSize)
{
    const auto size = std::min<qint64>(maxSize, this->received_.size());
    std::copy_n(this->received_.cbegin(), size, data);
    this->received_.remove(0, size);
    return size;
}

qint64 TwitchWebSocket::writeData(const char *data, qint64 size)
{
    if (!this->session_)
    {
        return -1;
    }

    // Queued by the WebSocket if it isn't open yet
    this->handle_.sendText(QByteArray(data, size));
    return size;
}

void TwitchWebSocket::onOpened()
{
    this->setSocketState(ConnectedState);
    Q_EMIT this->stateChanged(ConnectedState);
    if (this->state() == ConnectedState)
    {
        Q_EMIT this->connected();
    }
}

void TwitchWebSocket::onData(const QByteArray &data)
{
    this->received_ += data;
    Q_EMIT this->readyRead();
}

void TwitchWebSocket::onLost()
{
    const auto error = this->state() == ConnectedState ? RemoteHostClosedError
                                                       : NetworkError;
    this->setSocketError(error);
    this->setErrorString(QStringLiteral("The WebSocket was closed"));
    Q_EMIT this->errorOccurred(error);
    this->finish();
}

void TwitchWebSocket::finish()
{
    if (this->state() == UnconnectedState)
    {
        return;
    }
    const bool wasConnected = this->state() == ConnectedState;

    this->session_.reset();
    this->handle_.close();
    this->received_.clear();
    QIODevice::close();

    this->setSocketState(UnconnectedState);
    Q_EMIT this->stateChanged(UnconnectedState);
    if (wasConnected)
    {
        Q_EMIT this->disconnected();
    }
}

}  // namespace chatterino::satorino

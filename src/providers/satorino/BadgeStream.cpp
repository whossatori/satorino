// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/satorino/BadgeStream.hpp"

#include <QMetaObject>
#include <QScopedPointer>
#include <QRandomGenerator>

#include <algorithm>
#include <utility>

namespace chatterino::satorino {
namespace {

class Listener final : public WebSocketListener
{
public:
    explicit Listener(std::function<void(QByteArray)> notify)
        : notify_(std::move(notify))
    {
    }

    void onOpen() override {}
    void onBinaryMessage(QByteArray) override {}

    void onTextMessage(QByteArray data) override
    {
        // Quoted lowercase SHA-256, never an arbitrary URL or user input.
        if (data.size() == 66 && data.front() == '"' && data.back() == '"' &&
            std::all_of(data.begin() + 1, data.end() - 1, [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            }))
        {
            this->post(std::move(data));
        }
    }

    void onClose(std::unique_ptr<WebSocketListener>) override
    {
        this->post({});
    }

private:
    void post(QByteArray data)
    {
        QMetaObject::invokeMethod(
            this->dispatcher_.data(),
            [notify = this->notify_, data] {
                notify(data);
            },
            Qt::QueuedConnection);
    }

    // Constructed on the GUI thread. The socket thread queues callbacks
    // before releasing its dispatcher, even during application shutdown.
    QScopedPointer<QObject, QScopedPointerDeleteLater> dispatcher_{new QObject};
    std::function<void(QByteArray)> notify_;
};

}  // namespace

BadgeStream::BadgeStream(std::function<void()> reload)
{
    this->reconnect_.setSingleShot(true);
    this->refresh_.setSingleShot(true);
    QObject::connect(&this->reconnect_, &QTimer::timeout, [this] {
        if (this->session_)
        {
            this->retrySocket();  // No initial announcement.
            return;
        }
        this->connectSocket();
    });
    QObject::connect(&this->refresh_, &QTimer::timeout, [this, reload] {
        if (!this->pending().isEmpty())
        {
            // Retry if a request was already running or the download failed.
            this->refresh_.start(this->refreshMs_);
            this->refreshMs_ = std::min(120000, this->refreshMs_ * 2);
            reload();
        }
    });
}

void BadgeStream::setEnabled(bool enabled)
{
    if (this->enabled_ == enabled)
    {
        return;
    }
    this->enabled_ = enabled;
    if (enabled)
    {
        this->connectSocket();
        return;
    }
    this->session_.reset();
    this->socket_.close();
    this->reconnect_.stop();
    this->refresh_.stop();
    this->wanted_.clear();
    this->retryMs_ = 2000;
}

void BadgeStream::connectSocket()
{
    this->session_ = std::make_shared<Session>();
    auto listener = std::make_unique<Listener>(
        [this, session = std::weak_ptr<Session>(this->session_)](QByteArray tag) {
            if (session.expired())
            {
                return;
            }
            if (tag.isEmpty())
            {
                this->retrySocket();
                return;
            }
            this->reconnect_.stop();
            this->retryMs_ = 2000;
            this->announced(tag);
        });
    this->reconnect_.start(30000);
    this->socket_ = this->pool_.createSocket(
        WebSocketOptions{
            .url = QUrl(QStringLiteral("wss://satorino.satos.cc/api/badges/v2/ws")),
            .headers = {}},
        std::move(listener));
}

void BadgeStream::retrySocket()
{
    this->session_.reset();
    this->socket_.close();
    this->reconnect_.start(this->retryMs_ +
                           QRandomGenerator::global()->bounded(1000));
    this->retryMs_ = std::min(120000, this->retryMs_ * 2);
}

void BadgeStream::announced(const QByteArray &etag)
{
    this->wanted_ = etag;
    if (!this->pending().isEmpty())
    {
        this->refreshMs_ = 5000;
        if (!this->refresh_.isActive() || this->refresh_.remainingTime() > 750)
        {
            this->refresh_.start(150 + QRandomGenerator::global()->bounded(600));
        }
    }
}

void BadgeStream::applied(const QByteArray &etag)
{
    this->applied_ = etag;
    if (this->pending().isEmpty())
    {
        this->refresh_.stop();
    }
    else if (!this->refresh_.isActive())
    {
        this->refresh_.start(250);
    }
}

QByteArray BadgeStream::pending() const
{
    return this->wanted_ == this->applied_ ? QByteArray{} : this->wanted_;
}

}  // namespace chatterino::satorino

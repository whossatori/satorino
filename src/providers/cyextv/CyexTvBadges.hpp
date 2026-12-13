// SPDX-License-Identifier: MIT

#pragma once

#include "messages/Emote.hpp"
#include "providers/cyextv/CyexTvLookup.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QTimer>

#include <mutex>

namespace chatterino {

class MessageElement;
class NetworkResult;

class CyexTvBadges final : public QObject
{
public:
    void initialize();
    std::unique_ptr<MessageElement> badgeFor(const QString &id);

private:
    void pump();
    void handleResponse(const NetworkResult &result,
                        const cyextv::Request &request);
    EmotePtr emote(const QString &badgeId);

    // Message builders can run outside the GUI thread. Only the queue and
    // its cache cross that boundary. Never hold the lock for I/O or parsing.
    std::mutex mutex_;
    cyextv::LookupQueue queue_;
    QTimer timer_;
    QTimer layoutTimer_;
    bool inFlight_ = false;
    bool discard_ = false;
    QByteArray etag_;
    cyextv::Catalog catalog_;
    QHash<QString, EmotePtr> emotes_;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace chatterino

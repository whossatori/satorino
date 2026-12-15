// SPDX-License-Identifier: MIT

#pragma once

#include <QCache>
#include <QHash>
#include <QStringList>

#include <array>
#include <deque>
#include <memory>
#include <optional>

namespace chatterino {
class BadgeElement;
struct Emote;
}  // namespace chatterino

namespace chatterino::cyextv {

struct Badge {
    QString name;
    std::array<QString, 3> urls;  // 18, 36 and 72 px WebP.
};

using Catalog = QHash<QString, Badge>;
using Assignments = QHash<QString, QString>;
std::optional<Catalog> parseCatalog(const QByteArray &body);
std::optional<Assignments> parseUsers(const QByteArray &body,
                                      const Catalog &catalog);

// Shared by messages arriving before the batch completes. Only the GUI
// thread reads or fills these fields. No chatter identity in the element.
struct Pending {
    std::shared_ptr<BadgeElement> resolved;
    bool displayed = false;
};

struct Lookup {
    std::shared_ptr<const Emote> badge;
    std::shared_ptr<Pending> pending;
    bool wake = false;
};

struct Request {
    enum class Kind { Catalog, Users };
    Kind kind;
    QStringList ids;
};

class LookupQueue
{
public:
    Lookup lookup(const QString &id, qint64 now);
    qint64 waitMs(qint64 now) const;
    bool catalogDue(qint64 now) const;
    Request start(qint64 now);
    void catalogLoaded(qint64 now);
    std::shared_ptr<Pending> resolve(const QString &id,
                                     std::shared_ptr<const Emote> badge,
                                     qint64 now);
    void failed(const QStringList &batch, int status, const QByteArray &retry,
                qint64 now);
    void clearUsers();

private:
    struct Cached {
        std::shared_ptr<const Emote> badge;
        qint64 expires{};
    };
    QCache<QString, Cached> cache_{20000};
    QHash<QString, std::shared_ptr<Pending>> pending_;
    // Reconnect a later request to rows that survived a failed batch.
    QCache<QString, std::weak_ptr<Pending>> failedRows_{5000};
    std::deque<QString> order_;
    qint64 catalogAt_ = 0;
    qint64 batchAt_ = 0;
    qint64 nextStart_ = 0;
    int failures_ = 0;
    int attempts_ = 0;
};

}  // namespace chatterino::cyextv

#pragma once

#include "providers/seventv/paints/Paint.hpp"
#include "providers/seventv/SeventvLoad.hpp"

#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QJsonArray>
#include <QString>

#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <variant>

namespace chatterino {

namespace seventv::eventapi {
struct TwitchUser;
struct KickUser;
using User = std::variant<TwitchUser, KickUser>;
}  // namespace seventv::eventapi

class SeventvPaints
{
public:
    SeventvPaints();
    int overdue(qint64 now) const;

    void addPaint(const QJsonObject &paintJson);
    void assignPaintToUsers(const QString &paintID,
                            std::span<const seventv::eventapi::User> users);
    void clearPaintFromUsers(const QString &paintID,
                             std::span<const seventv::eventapi::User> users);

    /// Returns nullptr for paints the user hid, unless `includeHidden` is set.
    std::shared_ptr<Paint> getPaint(const QString &userName, bool kick,
                                    bool includeHidden = false) const;

    // satorino: paints for the window title.
    /// The paint ID in `input` (an ID or a 7TV link), or an empty string.
    static QString normalizePaintID(const QString &input);
    /// A paint whose definition is already known, hidden or not.
    std::shared_ptr<Paint> findPaint(const QString &paintID) const;
    /// Asks 7TV for a paint by its normalized ID. `paintsChanged` follows once
    /// it's known; nothing happens if it doesn't exist.
    static void fetchPaint(const QString &paintID);
    /// Definitions or assignments changed. Invoked on the GUI thread.
    pajlada::Signals::NoArgSignal paintsChanged;

    bool isPaintHidden(const QString &paintID) const;
    /// Must be called from the GUI thread.
    void hidePaint(const QString &paintID, const QString &paintName);
    /// Must be called from the GUI thread.
    void unhidePaint(const QString &paintID);

private:
    void updateHiddenPaints();

    mutable std::shared_mutex mutex_;
    // satorino: entitlements may precede their definitions.
    seventv::PendingAssignments<QString> pendingTwitch_;
    seventv::PendingAssignments<QString> pendingKick_;

    std::unordered_map<QString, std::shared_ptr<Paint>> kickPaintMap_;

    std::unordered_map<QString, std::shared_ptr<Paint>> twitchPaintMap_;

    std::unordered_map<QString, std::shared_ptr<Paint>> knownPaints_;

    std::unordered_set<QString> hiddenPaintIDs_;

    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino

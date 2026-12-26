// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/BadgeFarm.hpp"

#include <boost/signals2/connection.hpp>
#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace chatterino::satorino {

/// Earns global Twitch badges for the current account by watching streams
/// without showing them. Only one stream is watched at a time.
///
/// Must only be used from the GUI thread.
class BadgeFarmer : public QObject
{
public:
    struct Item {
        FarmBadge badge;
        FarmState state;
    };

    explicit BadgeFarmer(QObject *parent);

    /// Null until the main window was created
    static BadgeFarmer *instance();

    /// Starts farming the selected badges, or all if none are selected
    void enable();
    void disable();

    /// Keeps the badges up to date while they're visible, even when it's off
    void setVisible(bool visible);
    void refresh();

    const std::vector<Item> &items() const;
    /// The badges or what the account has of them aren't known yet
    bool isLoading() const;
    /// What it's doing right now, or what went wrong
    QString status() const;
    /// The badge that's being earned. Empty if there's none.
    QString activeKey() const;

    pajlada::Signals::NoArgSignal changed;

private:
    using JsonCallback = std::function<void(const QJsonObject &)>;
    using ErrorCallback = std::function<void(const QString &)>;

    struct Attempt {
        qint64 deferUntil = 0;
        qint64 finishingSince = 0;
        int failures = 0;
        int stalls = 0;
        QString note;
    };

    struct Active {
        QString key;
        std::optional<FarmStream> stream;
        QUrl playlist;
        /// When a segment was last loaded
        qint64 lastWatched = 0;
        /// Watched time that Twitch hasn't counted
        qint64 uncountedMs = 0;
        int minutes = -1;
        int completedDays = -1;
    };

    struct Search {
        FarmBadge badge;
        std::vector<FarmStream> streams;
        size_t next = 0;
        /// The first stream with Drops, used if no stream shows the reward
        std::optional<FarmStream> fallback;
    };

    struct CachedCampaigns {
        qint64 until = 0;
        QJsonArray campaigns;
    };

    /// Stops watching and ignores answers to running requests
    void cancel();
    /// Forgets everything about the previous account
    void reset();
    void step();
    void farm(qint64 now);
    /// Nothing can be watched. Turns itself off once everything is done.
    void idle(qint64 now);

    /// Marks the start of a chain of requests
    void begin();
    /// Marks its end
    void finish(bool stepAgain);
    /// Skips the callback if the farmer was reset in the meantime
    template <typename... Args>
    std::function<void(Args...)> guard(std::function<void(Args...)> callback);

    void gql(const QJsonObject &payload, bool authorized,
             JsonCallback onSuccess, ErrorCallback onError);
    void getPlaylist(const QUrl &url,
                     std::function<void(const QString &)> onSuccess,
                     ErrorCallback onError);

    void loadCatalog();
    /// @returns false if there's no login
    bool loadAccount();
    void handleAccount(const QJsonObject &data);
    void evaluate(qint64 now);

    void findStream(const FarmBadge &badge);
    void tryStream(const std::shared_ptr<Search> &search);
    void tryDailyReward(const std::shared_ptr<Search> &search,
                        const FarmStream &stream, const QJsonArray &campaigns);
    void selectTrack(const FarmProgress &progress, const FarmStream &stream);
    void startStream(const FarmStream &stream);
    void searchFailed(const QString &error);

    void watch();
    void openPlaylist(const QString &signature, const QString &token);
    void loadSegments();
    void watched();
    void watchFailed(const QString &error);

    /// Leaves the active badge alone for a while
    void defer(qint64 ms, const QString &note);

    bool isWanted(const FarmBadge &badge) const;
    const Item *find(const QString &key) const;
    void setStatus(const QString &status);

    QTimer timer_;
    QNetworkAccessManager network_;
    std::uint64_t generation_ = 0;
    bool busy_ = false;
    qint64 busySince_ = 0;
    bool visible_ = false;

    QString userId_;
    QString login_;
    QString token_;

    std::vector<FarmBadge> catalog_;
    QSet<QString> owned_;
    QJsonArray campaigns_;
    qint64 nextCatalog_ = 0;
    qint64 nextAccount_ = 0;
    qint64 accountLoadedAt_ = 0;
    QString catalogError_;
    QString accountError_;

    std::vector<Item> items_;
    std::optional<Active> active_;
    QHash<QString, Attempt> attempts_;
    /// Ends of the days that are done, by badge
    QHash<QString, qint64> doneWindows_;
    /// Channels that didn't work, with the time to try them again
    QHash<QString, qint64> skippedChannels_;
    QHash<QString, CachedCampaigns> channelCampaigns_;
    /// Track selections made by the farmer
    QHash<QString, QString> lanes_;
    QString status_;

    pajlada::Signals::SignalHolder connections_;
    boost::signals2::scoped_connection accountConnection_;
};

}  // namespace chatterino::satorino

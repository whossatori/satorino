// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>
#include <vector>

// Rules of the badge farmer, without any requests. Based on
// https://github.com/FrostyDeFreeze/twitch-badge-farmer
// Copyright (c) 2026 FrostyDeFreeze (MIT)
//
// All times are in milliseconds since the epoch. Zero means "none".
// Badges are identified by "<set ID>:<version>".

namespace chatterino::satorino {

/// A badge that's earned by watching streams, as listed by StreamDatabase
struct FarmBadge {
    /// A part of the event that ends before the event itself
    struct Stage {
        qint64 endsAt = 0;
        /// Days that must be completed until then
        int days = 0;
    };

    QString key;
    QString title;
    QString description;
    QString image;
    int minutes = 0;
    /// Minutes are needed on this many days. Zero if days don't matter.
    int days = 0;
    qint64 startsAt = 0;
    qint64 endsAt = 0;
    /// Empty if every category counts
    QStringList categories;
    QStringList categoryNames;
    /// Channel IDs; empty if every channel counts
    QStringList channels;
    /// Names Twitch may use for the reward
    QStringList rewardNames;
    /// One badge of every list is needed first.
    std::vector<QStringList> unlocks;
    std::vector<Stage> stages;
    bool needsSubscription = false;
};

/// What Twitch counted so far
struct FarmProgress {
    QString campaignId;
    QString rewardId;
    int minutes = 0;
    int requiredMinutes = 0;
    int days = 0;
    int completedDays = 0;
    qint64 windowStartsAt = 0;
    qint64 windowEndsAt = 0;
    qint64 nextEligibleAt = 0;
    /// Only one lane of a track counts at a time.
    QString track;
    QString lane;
    bool finished = false;
};

enum class FarmStatus {
    /// Can be watched now
    Ready,
    /// Today's minutes are done
    WaitingForDay,
    /// Everything was watched, but Twitch hasn't granted the badge yet
    Finishing,
    Upcoming,
    Locked,
    TooLate,
    Owned,
};

struct FarmState {
    FarmStatus status = FarmStatus::Ready;
    int minutes = 0;
    int requiredMinutes = 0;
    int days = 0;
    int completedDays = 0;
    /// When the status changes, if that's known
    qint64 until = 0;
    /// Why it's locked
    QString reason;
    /// Something was already watched
    bool started = false;

    /// Watched minutes on all days
    int totalWatched() const;
    int totalRequired() const;
};

struct FarmStream {
    QString channelId;
    QString login;
    QString categoryId;
    int viewers = 0;
};

/// Badges from https://api.streamdatabase.com/events that can be earned by
/// watching and haven't ended. Empty if the format is unknown.
std::optional<std::vector<FarmBadge>> parseFarmCatalog(const QJsonObject &root,
                                                       qint64 now);

/// Progress of a group of daily rewards, if it grants the badge for watching
std::optional<FarmProgress> dailyFarmProgress(const QJsonObject &group,
                                              const QString &key, qint64 now);

/// The daily reward for a badge in the campaigns of an account or a channel
std::optional<FarmProgress> findDailyReward(const QString &key,
                                            const QJsonArray &campaigns,
                                            qint64 now);

/// The progress of a badge in the campaigns of an account
std::optional<FarmProgress> findFarmProgress(const FarmBadge &badge,
                                             const QJsonArray &campaigns,
                                             qint64 now);

/// Whether watching the stream counts for a badge without daily minutes.
/// @param listed Campaigns Twitch shows on the channel
/// @param inventory Campaigns the account already started
bool streamHasFarmDrop(const FarmBadge &badge, const FarmStream &stream,
                       const QJsonArray &listed, const QJsonArray &inventory,
                       qint64 now);

/// When the next daily minutes count, or zero if they count now
/// @param doneWindow End of a day that's known to be completed
qint64 farmOpensAt(const FarmProgress &progress, qint64 doneWindow, qint64 now);

FarmState evaluateFarmBadge(const FarmBadge &badge, const QSet<QString> &owned,
                            const QJsonArray &campaigns, qint64 doneWindow,
                            qint64 now);

/// Whether `a` should be watched before `b`
bool farmBefore(const FarmBadge &a, const FarmState &stateA, const FarmBadge &b,
                const FarmState &stateB);

/// Short description of the time that's left
QString farmText(const FarmState &state);

/// The smallest video quality of a master playlist. Invalid without any.
QUrl farmVariant(const QString &playlist, const QUrl &base);

/// Current segments of a live playlist. Empty if the stream ended.
std::vector<QUrl> farmSegments(const QString &playlist, const QUrl &base);

}  // namespace chatterino::satorino

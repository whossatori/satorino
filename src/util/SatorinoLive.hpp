// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>  // satorino: public retry metadata type
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QStringList>

#include <map>
#include <optional>
#include <vector>

namespace chatterino::satorino {

// Shared live/game presentation; stock dot and game highlight stay independent of pin/redeem ink.
enum class LiveIndicator { None, Dot, Game };
QStringList normalizedLines(const QString &text);
bool gameMatches(const QString &list, const QString &name,
                 const QString &id = {});
LiveIndicator liveIndicator(bool live, bool game);
QString normalizedLogin(const QString &login);
bool discordWebhookValid(const QString &url);
enum class LiveEvent { GoLive, Title, Offline };

struct DiscordEvents {
    bool enabled = false;
    bool goLive = true;
    bool title = false;
    bool offline = false;

    bool allows(LiveEvent event) const;
};

bool discordPingValid(const QString &ping);
QJsonObject discordEventMessage(QString content, const QString &ping,
                                const QString &suffix = {});
QString offlineMessage(const QString &name, std::optional<qint64> seconds);

class WebhookPacing
{
public:
    bool completed(int status, int retries, const QByteArray &retryAfter,
                   qint64 nowMs, const QDateTime &utcNow);
    int waitMs(qint64 nowMs) const;

private:
    qint64 next_ = 0;
};

bool discordUserIdValid(const QString &userId);
QJsonObject discordWebhookMessage(QString content, const QString &userId,
                                  const QString &suffix = {});
QJsonObject liveWebhookMessage(const QString &login, const QString &displayName,
                               const QString &title, const QString &game,
                               const QString &userId = {});
std::optional<int> webhookRetryDelay(int status, int retries,
                                     const QByteArray &retryAfter,
                                     const QDateTime &now);

// Split membership only. No channel ownership, subscriptions or stream data.
class OpenChannels
{
public:
    QStringList update(const QObject *split, const QStringList &logins);
    QStringList selected(const QStringList &manual, bool allOpen) const;

private:
    QHash<const QObject *, QStringList> splits_;
};

struct StreamObservation {
    bool live = false;
    QString streamId;
    QString title;
    QDateTime startedAt;
};

struct Transition {
    bool goLive = false;
    bool offline = false;
    std::optional<qint64> duration;
    bool titlePending = false;
};

struct TitleChange {
    QString login;
    QString before;
    QString after;
};

class GoLiveTracker
{
public:
    static constexpr qint64 COOLDOWN_MS = 10 * 60 * 1000;
    static constexpr int MAX_STREAMERS = 512;
    bool observe(const QString &login, bool live, const QString &streamId,
                 qint64 nowMs);
    static constexpr int TITLE_QUIET_MS = 60000;
    Transition update(const QString &login, const StreamObservation &stream,
                      qint64 nowMs, const QDateTime &utcNow, bool watchTitles);
    std::vector<TitleChange> takeTitles(qint64 nowMs, int &nextDelay);
    void cancelTitles();
    void retain(const QStringList &logins);
    void resetBaseline(const QString &login);

private:
    struct State {
        bool live = false;
        QString streamId;
        std::optional<qint64> sentAt;
        qint64 observedAt = 0;
        QString title;
        QDateTime startedAt;
        std::optional<QString> previousTitle;
        qint64 titleDue = 0;
    };
    size_t capacity_ = MAX_STREAMERS;
    std::map<QString, State> states_;
};

}  // namespace chatterino::satorino

// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "util/SatorinoLive.hpp"

#include <QJsonArray>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <limits>

namespace chatterino::satorino {

QStringList normalizedLines(const QString &text)
{
    QStringList result;
    for (const auto &line : text.split('\n'))
    {
        const auto value = line.trimmed()
                               .normalized(QString::NormalizationForm_C)
                               .toCaseFolded();
        if (!value.isEmpty() && !result.contains(value))
        {
            result.push_back(value);
        }
    }
    return result;
}

bool gameMatches(const QString &list, const QString &name, const QString &id)
{
    const auto entries = normalizedLines(list);
    const auto canonical = [](const QString &value) {
        return value.trimmed()
            .normalized(QString::NormalizationForm_C)
            .toCaseFolded();
    };
    return (!name.trimmed().isEmpty() && entries.contains(canonical(name))) ||
           (!id.trimmed().isEmpty() && entries.contains(canonical(id)));
}

LiveIndicator liveIndicator(bool live, bool game)
{
    return !live  ? LiveIndicator::None
           : game ? LiveIndicator::Game
                  : LiveIndicator::Dot;
}

QString normalizedLogin(const QString &login)
{
    const auto value = login.trimmed().toLower();
    return !value.isEmpty() && value.size() <= 25 &&
                   std::all_of(value.begin(), value.end(),
                               [](QChar c) {
                                   return (c >= 'a' && c <= 'z') ||
                                          (c >= '0' && c <= '9') || c == '_';
                               })
               ? value
               : QString{};
}

bool discordWebhookValid(const QString &value)
{
    if (value.size() > 4096)
        return false;
    const QUrl url(value.trimmed(), QUrl::StrictMode);
    static const QSet<QString> hosts{
        "discord.com",        "discordapp.com",     "ptb.discord.com",
        "canary.discord.com", "ptb.discordapp.com", "canary.discordapp.com"};
    if (!url.isValid() || url.scheme() != "https" ||
        !hosts.contains(url.host().toLower()) || !url.userInfo().isEmpty() ||
        (url.port() != -1 && url.port() != 443) || url.hasFragment())
    {
        return false;
    }
    const auto path = url.path();
    const auto parts = path.split('/', Qt::SkipEmptyParts);
    return path.startsWith("/api/webhooks/") && parts.size() >= 4 &&
           !parts.contains("..") && !parts.contains(".") &&
           !path.contains('\\');
}

bool discordUserIdValid(const QString &userId)
{
    if (userId.isEmpty() || userId.size() > 20 || userId.startsWith('0') ||
        !std::all_of(userId.cbegin(), userId.cend(), [](QChar digit) {
            return digit >= '0' && digit <= '9';
        }))
    {
        return false;
    }

    bool valid = false;
    userId.toULongLong(&valid);
    return valid;
}

bool DiscordEvents::allows(LiveEvent event) const
{
    if (!this->enabled)
    {
        return false;
    }
    switch (event)
    {
        case LiveEvent::GoLive:
            return this->goLive;
        case LiveEvent::Title:
            return this->title;
        case LiveEvent::Offline:
            return this->offline;
    }
    return false;
}

namespace {

struct DiscordPing {
    QString prefix;
    QJsonObject mentions{{"parse", QJsonArray{}}};
};

std::optional<DiscordPing> parsePing(QString value)
{
    value = value.trimmed();
    DiscordPing ping;
    if (value.isEmpty())
    {
        return ping;
    }
    if (value == "@everyone" || value == "@here")
    {
        ping.prefix = value + " ";
        ping.mentions.insert("parse", QJsonArray{"everyone"});
        return ping;
    }
    const bool role = value.startsWith("<@&");
    if (value.startsWith("<@") && value.endsWith('>'))
    {
        value.chop(1);
        value.remove(0, role || value.startsWith("<@!") ? 3 : 2);
    }
    if (!discordUserIdValid(value))
    {
        return std::nullopt;
    }
    ping.prefix = (role ? "<@&" : "<@") + value + "> ";
    ping.mentions.insert(role ? "roles" : "users", QJsonArray{value});
    return ping;
}

}  // namespace

bool discordPingValid(const QString &ping)
{
    return parsePing(ping).has_value();
}

QJsonObject discordWebhookMessage(QString content, const QString &userId,
                                  const QString &suffix)
{
    return discordEventMessage(std::move(content),
                               discordUserIdValid(userId) ? userId : QString{},
                               suffix);
}

QJsonObject discordEventMessage(QString content, const QString &ping,
                                const QString &suffix)
{
    const auto parsed = parsePing(ping).value_or(DiscordPing{});
    // Discord groups both mass mentions under one permission. Only the
    // trusted prefix may use it, even if the title contains another ping.
    if (!parsed.prefix.isEmpty())
    {
        content.replace("@", QStringLiteral("@\u200B"));
        content.prepend(parsed.prefix);
    }

    const auto limit = 2000 - suffix.size();
    if (content.size() > limit)
    {
        content = content.left(limit - 1);
        if (!content.isEmpty() &&
            content.at(content.size() - 1).isHighSurrogate())
        {
            content.chop(1);
        }
        content += QChar(0x2026);
    }
    return {{"content", content + suffix}, {"allowed_mentions", parsed.mentions}};
}

QJsonObject liveWebhookMessage(const QString &login, const QString &displayName,
                               const QString &title, const QString &game,
                               const QString &userId)
{
    const auto name = normalizedLogin(login);
    if (name.isEmpty())
    {
        return {};
    }
    const QString body =
        (displayName.isEmpty() ? name : displayName.simplified()) +
        " is live: " + title.simplified() + " — " + game.simplified();
    return discordEventMessage(body, userId, " https://twitch.tv/" + name);
}

QString offlineMessage(const QString &name, std::optional<qint64> seconds)
{
    QString text = name + " went offline";
    if (seconds)
    {
        text += QString(" after %1h %2m").arg(*seconds / 3600).arg(*seconds / 60 % 60);
    }
    return text;
}

namespace {

std::optional<qint64> webhookWait(const QByteArray &header, int retries,
                                  const QDateTime &now)
{
    double seconds = 1 << std::clamp(retries, 0, 2);
    if (!header.isEmpty())
    {
        bool numeric = false;
        seconds = header.toDouble(&numeric);
        if (!numeric)
        {
            auto date = QString::fromLatin1(header);
            if (date.endsWith(" GMT"))
            {
                date.chop(3);
                date += "+0000";
            }
            const auto when = QDateTime::fromString(date, Qt::RFC2822Date);
            if (!when.isValid())
            {
                return std::nullopt;
            }
            return std::max<qint64>(1000, now.msecsTo(when));
        }
    }
    if (!std::isfinite(seconds) || seconds < 0)
    {
        return std::nullopt;
    }
    if (seconds >= std::numeric_limits<qint64>::max() / 1000.0)
    {
        return std::numeric_limits<qint64>::max();
    }
    return std::max<qint64>(1000, static_cast<qint64>(std::ceil(seconds * 1000)));
}

}  // namespace

std::optional<int> webhookRetryDelay(int status, int retries,
                                     const QByteArray &retryAfter,
                                     const QDateTime &now)
{
    if (retries < 0 || retries >= 2 ||
        (status != 429 && (status < 500 || status > 599)))
    {
        return std::nullopt;
    }
    const auto wait = webhookWait(retryAfter, retries, now);
    if (!wait || *wait > 300000)
    {
        return std::nullopt;
    }
    return static_cast<int>(*wait);
}

bool WebhookPacing::completed(int status, int retries,
                              const QByteArray &retryAfter, qint64 nowMs,
                              const QDateTime &utcNow)
{
    // Keep the pause even when this item drops or the queue becomes empty.
    const auto retry = webhookRetryDelay(status, retries, retryAfter, utcNow);
    qint64 wait = retry.value_or(500);
    if (status == 429)
    {
        wait = webhookWait(retryAfter, retries, utcNow).value_or(5000);
    }
    this->next_ = nowMs + std::min(wait, std::numeric_limits<qint64>::max() - nowMs);
    // Bounded delivery retries share the same deadline, including drops.
    if (status == 0)
    {
        this->next_ = nowMs + (retries == 0 ? 1000 : 2000);
    }
    return retry.has_value() || ((status == 429 || status == 0) && retries < 2);
}

int WebhookPacing::waitMs(qint64 nowMs) const
{
    return static_cast<int>(std::clamp<qint64>(
        this->next_ - nowMs, 0, std::numeric_limits<int>::max()));
}

QStringList OpenChannels::update(const QObject *split, const QStringList &logins)
{
    const auto before = this->selected({}, true);
    QStringList opened;
    for (const auto &login : logins)
    {
        const auto name = normalizedLogin(login);
        if (!name.isEmpty() && !opened.contains(name))
        {
            opened.append(name);
        }
    }
    if (opened.isEmpty())
    {
        this->splits_.remove(split);
    }
    else
    {
        this->splits_.insert(split, opened);
    }
    // A second view of an already open channel shares the first baseline.
    for (const auto &name : before)
    {
        opened.removeAll(name);
    }
    return opened;
}

QStringList OpenChannels::selected(const QStringList &manual, bool allOpen) const
{
    QStringList selected;
    for (const auto &login : manual)
    {
        const auto name = normalizedLogin(login);
        if (!name.isEmpty())
        {
            selected.append(name);
        }
    }
    if (allOpen)
    {
        for (const auto &split : this->splits_)
        {
            selected.append(split);
        }
    }
    selected.removeDuplicates();
    return selected;
}

void GoLiveTracker::resetBaseline(const QString &login)
{
    this->states_.erase(normalizedLogin(login));
}

bool GoLiveTracker::observe(const QString &login, bool live,
                            const QString &streamId, qint64 nowMs)
{
    return this->update(login, {live, streamId, {}, {}}, nowMs, {}, false).goLive;
}

Transition GoLiveTracker::update(const QString &login,
                                const StreamObservation &stream, qint64 nowMs,
                                const QDateTime &utcNow, bool watchTitles)
{
    Transition event;
    const auto name = normalizedLogin(login);
    if (name.isEmpty())
    {
        return event;
    }
    auto it = this->states_.find(name);
    const bool first = it == this->states_.end();
    if (first)
    {
        if (this->states_.size() >= this->capacity_)
        {
            const auto oldest = std::min_element(
                this->states_.begin(), this->states_.end(),
                [](const auto &a, const auto &b) {
                    return a.second.observedAt < b.second.observedAt;
                });
            this->states_.erase(oldest);
        }
        it = this->states_.try_emplace(name).first;
    }
    auto &state = it->second;
    event.goLive = !first && !state.live && stream.live &&
                   !stream.streamId.isEmpty() && stream.streamId != state.streamId &&
                   (!state.sentAt || nowMs - *state.sentAt >= COOLDOWN_MS);
    event.offline = state.live && !stream.live;
    if (event.offline && state.startedAt.isValid() && utcNow.isValid() &&
        state.startedAt <= utcNow)
    {
        event.duration = state.startedAt.secsTo(utcNow);
    }
    const bool sameStream = state.live && stream.live &&
                            stream.streamId == state.streamId;
    if (!sameStream || !watchTitles)
    {
        state.previousTitle.reset();
    }
    else if (stream.title != state.title)
    {
        if (!state.previousTitle)
        {
            state.previousTitle = state.title;
        }
        if (stream.title == *state.previousTitle)
        {
            state.previousTitle.reset();
        }
        state.titleDue = nowMs + TITLE_QUIET_MS;
    }
    event.titlePending = state.previousTitle.has_value();
    state.live = stream.live;
    state.title = stream.title;
    if (!sameStream || stream.startedAt.isValid())
    {
        state.startedAt = stream.startedAt;
    }
    state.observedAt = nowMs;
    if (stream.live && !stream.streamId.isEmpty())
    {
        state.streamId = stream.streamId;
    }
    if (event.goLive)
    {
        state.sentAt = nowMs;
    }
    return event;
}

std::vector<TitleChange> GoLiveTracker::takeTitles(qint64 nowMs, int &nextDelay)
{
    std::vector<TitleChange> changes;
    nextDelay = 0;
    for (auto &[login, state] : this->states_)
    {
        if (!state.previousTitle)
        {
            continue;
        }
        if (state.titleDue > nowMs)
        {
            const auto delay = static_cast<int>(state.titleDue - nowMs);
            nextDelay = nextDelay == 0 ? delay : std::min(nextDelay, delay);
            continue;
        }
        changes.push_back({login, *state.previousTitle, state.title});
        state.previousTitle.reset();
    }
    return changes;
}

void GoLiveTracker::cancelTitles()
{
    for (auto &entry : this->states_)
    {
        entry.second.previousTitle.reset();
    }
}

void GoLiveTracker::retain(const QStringList &logins)
{
    QSet<QString> keep;
    for (const auto &name : logins)
    {
        keep.insert(normalizedLogin(name));
    }
    // A large explicit selection must not evict another selected baseline.
    this->capacity_ = std::max<size_t>(MAX_STREAMERS, keep.size());
    std::erase_if(this->states_, [&](const auto &entry) {
        return !keep.contains(entry.first);
    });
}

}  // namespace chatterino::satorino

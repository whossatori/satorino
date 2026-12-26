// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "util/BadgeFarm.hpp"

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QStringBuilder>
#include <QTime>
#include <QTimeZone>

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

namespace chatterino::satorino {

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MINUTE_MS = 60'000;
constexpr qint64 DAY_MS = 24 * 60 * MINUTE_MS;
/// Twitch needs a moment to count the last minutes.
constexpr qint64 FINISH_MARGIN_MS = 2 * MINUTE_MS;
constexpr int DAY_SECONDS = 24 * 60 * 60;

/// Campaigns in "Special Events" count in every category.
const QStringList SPECIAL_EVENTS{u"509663"_s, u"509672"_s};

template <typename Predicate>
bool anyOf(const QJsonArray &array, const Predicate &predicate)
{
    for (const auto &value : array)
    {
        if (predicate(QJsonValue(value)))
        {
            return true;
        }
    }
    return false;
}

QString normalizeName(const QString &name)
{
    static const QRegularExpression separators(
        u"[^\\p{L}\\p{N}]+"_s, QRegularExpression::UseUnicodePropertiesOption);
    return name.toLower().replace(separators, u" "_s).trimmed();
}

QString badgeKey(const QString &setId, const QJsonValue &version)
{
    const auto id = version.toVariant().toString();
    if (setId.isEmpty() || id.isEmpty())
    {
        return {};
    }
    return setId % u':' % id;
}

/// Milliseconds since the epoch, or zero
qint64 parseTime(const QJsonValue &value)
{
    const auto time =
        QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    return time.isValid() ? time.toMSecsSinceEpoch() : 0;
}

/// Reads "<prefix>_at_date" and "<prefix>_at_time", in UTC
qint64 parseDate(const QJsonObject &object, const QJsonObject &fallback,
                 const QString &prefix)
{
    const auto dateKey = QString(prefix % u"_at_date");
    const auto timeKey = QString(prefix % u"_at_time");

    auto date = object[dateKey].toString();
    auto time = object[timeKey].toString();
    if (date.isEmpty())
    {
        date = fallback[dateKey].toString();
        if (time.isEmpty())
        {
            time = fallback[timeKey].toString();
        }
    }
    const auto day = QDate::fromString(date, Qt::ISODate);
    auto clock = QTime::fromString(time, Qt::ISODate);
    if (time.isEmpty())
    {
        clock = prefix == u"end" ? QTime(23, 59, 59) : QTime(0, 0);
    }
    if (!day.isValid() || !clock.isValid())
    {
        return 0;
    }
    return QDateTime(day, clock, QTimeZone::utc()).toMSecsSinceEpoch();
}

/// Twitch uses the full title or the part after the last " - ", either one
/// possibly followed by " Badge".
QStringList rewardNames(const QString &title)
{
    QStringList names;
    for (const auto &name : {title, title.split(u" - "_s).last()})
    {
        for (const auto &variant : {name, QString(name % u" Badge")})
        {
            const auto normalized = normalizeName(variant);
            if (!normalized.isEmpty() && !names.contains(normalized))
            {
                names.append(normalized);
            }
        }
    }
    return names;
}

/// Reads what has to be done for a badge
bool parseObjectives(const QJsonArray &objectives, FarmBadge &badge)
{
    bool daily = false;
    int days = 0;
    for (const auto &group : objectives)
    {
        QStringList unlocks;
        QJsonObject watch;
        bool subscription = false;
        for (const auto &value : group.toArray())
        {
            const auto objective = value.toObject();
            const auto type = objective["type"_L1].toString();
            if (type == u"twitch_unlock")
            {
                for (const auto &needed :
                     objective["twitch_global_chat_badges"_L1].toArray())
                {
                    const auto key = badgeKey(needed["set_id"_L1].toString(),
                                              needed["version"_L1]["id"_L1]);
                    if (!key.isEmpty())
                    {
                        unlocks.append(key);
                    }
                }
            }
            else if (type == u"twitch_watch" &&
                     objective["minutes"_L1].toInt() > 0)
            {
                const auto total = [](const QJsonObject &o) {
                    return qint64{o["minutes"_L1].toInt()} *
                           o["days"_L1].toInt(1);
                };
                if (watch.isEmpty() || total(objective) < total(watch))
                {
                    watch = objective;
                }
            }
            else if (type == u"twitch_subscription" ||
                     type == u"twitch_gift_subscription")
            {
                subscription = true;
            }
        }

        if (!watch.isEmpty())
        {
            const auto minutes = watch["minutes"_L1].toInt();
            if (badge.minutes != 0 && badge.minutes != minutes)
            {
                return false;
            }
            badge.minutes = minutes;
            daily = daily || days > 0 || watch["days"_L1].isDouble();
            days += std::max(1, watch["days"_L1].toInt(1));
            if (const auto endsAt = parseDate(watch, {}, u"end"_s); endsAt > 0)
            {
                badge.stages.push_back({.endsAt = endsAt, .days = days});
            }
        }
        else if (!unlocks.isEmpty())
        {
            badge.unlocks.push_back(unlocks);
        }
        else if (subscription)
        {
            badge.needsSubscription = true;
        }
        else
        {
            return false;
        }
    }
    badge.days = daily ? days : 0;
    return badge.minutes > 0;
}

/// Reads where the badge can be earned
bool parseRestrictions(const QJsonObject &availability, FarmBadge &badge)
{
    const auto categories = availability["categories"_L1];
    const auto channels = availability["channels"_L1];
    if (categories.isUndefined() || channels.isUndefined())
    {
        return false;
    }
    for (const auto &category : categories.toArray())
    {
        const auto id = category["game"_L1]["id"_L1].toString();
        if (id.isEmpty())
        {
            return false;
        }
        badge.categories.append(id);
        badge.categoryNames.append(category["game"_L1]["name"_L1].toString());
    }
    for (const auto &channel : channels.toArray())
    {
        const auto id = channel["user"_L1]["id"_L1].toString();
        if (id.isEmpty())
        {
            return false;
        }
        badge.channels.append(id);
    }
    const auto count = availability["channel_count"_L1];
    return !count.isDouble() || count.toInt() == badge.channels.size();
}

std::optional<FarmBadge> parseAvailability(const QJsonObject &event,
                                           const QJsonObject &current,
                                           const QJsonObject &availability,
                                           qint64 now)
{
    const auto version = current["version"_L1].toObject();
    const auto cost = availability["cost"_L1].toString();
    const auto chance = availability["chance_denominator"_L1];

    FarmBadge badge;
    badge.key = badgeKey(current["set_id"_L1].toString(), version["id"_L1]);
    badge.startsAt = parseDate(availability, event, u"start"_s);
    badge.endsAt = parseDate(availability, event, u"end"_s);
    if (badge.key.isEmpty() || badge.startsAt == 0 || badge.endsAt <= now ||
        badge.startsAt >= badge.endsAt || event["hidden"_L1].toBool() ||
        availability["hidden"_L1].toBool() ||
        availability["scope"_L1].toString() != u"global" ||
        availability["revocable"_L1].toBool() ||
        (chance.isDouble() && chance.toDouble() != 1) ||
        !parseObjectives(availability["objectives"_L1].toArray(), badge) ||
        !parseRestrictions(availability, badge))
    {
        return {};
    }
    // Watching for a paid badge only helps after paying for it or for the
    // badge before it.
    const bool alreadyPaid =
        badge.days > 0 && (badge.needsSubscription || !badge.unlocks.empty());
    if (cost != u"free" && !(cost == u"paid" && alreadyPaid))
    {
        return {};
    }

    badge.title = version["title"_L1].toString();
    if (badge.title.isEmpty())
    {
        badge.title = current["set_id"_L1].toString();
    }
    badge.description = version["description"_L1].toString();
    badge.rewardNames = rewardNames(badge.title);
    if (const auto image = version["image_url_4x"_L1].toString();
        image.startsWith(u"https://static-cdn.jtvnw.net/"))
    {
        badge.image = image;
    }
    return badge;
}

bool campaignRuns(const QJsonObject &campaign, qint64 now)
{
    const auto startsAt = parseTime(campaign["startAt"_L1]);
    const auto endsAt = parseTime(campaign["endAt"_L1]);
    return startsAt <= now && (endsAt == 0 || endsAt > now);
}

/// Badges a group grants. Pools grant one per completed day.
QStringList groupBadges(const QJsonObject &group)
{
    const auto rewards = group["rewards"_L1].toArray();
    if (rewards.size() != 1)
    {
        return {};
    }
    const auto reward = rewards.first().toObject();
    const auto items = reward["distributionType"_L1].toString() == u"POOL"
                           ? reward["pool"_L1]["rewards"_L1].toArray()
                           : rewards;
    QStringList keys;
    for (const auto &item : items)
    {
        const auto badge = item["dropDetail"_L1]["badge"_L1];
        const auto key =
            badgeKey(badge["setID"_L1].toString(), badge["version"_L1]);
        if (item["distributionType"_L1].toString() != u"BADGE" || key.isEmpty())
        {
            return {};
        }
        keys.append(key);
    }
    return keys;
}

bool dropMatches(const FarmBadge &badge, const QJsonObject &campaign,
                 const QJsonObject &drop, qint64 now)
{
    const auto game = campaign["game"_L1]["id"_L1].toString();
    if (!campaignRuns(campaign, now) ||
        (!game.isEmpty() && !badge.categories.isEmpty() &&
         !badge.categories.contains(game) && !SPECIAL_EVENTS.contains(game)))
    {
        return false;
    }
    if (drop["requiredMinutesWatched"_L1].toInt() <= 0 ||
        drop["requiredSubs"_L1].toInt() > 0 ||
        !drop["self"_L1]["hasPreconditionsMet"_L1].toBool(true) ||
        parseTime(drop["startAt"_L1]) > now ||
        parseTime(drop["endAt"_L1]) <= now)
    {
        return false;
    }
    return anyOf(drop["benefitEdges"_L1].toArray(), [&](const auto &edge) {
        return badge.rewardNames.contains(
            normalizeName(edge["benefit"_L1]["name"_L1].toString()));
    });
}

using Match = std::pair<QJsonObject, QJsonObject>;

/// The minutes decide between several drops. A single one is trusted.
std::optional<Match> pickDrop(const FarmBadge &badge,
                              const std::vector<Match> &matches)
{
    for (const auto &match : matches)
    {
        if (match.second["requiredMinutesWatched"_L1].toInt() == badge.minutes)
        {
            return match;
        }
    }
    if (matches.size() == 1)
    {
        return matches.front();
    }
    return {};
}

/// Playlists only link to these hosts.
bool isVideoHost(const QUrl &url)
{
    const auto host = url.host();
    return url.scheme() == u"https" && url.userInfo().isEmpty() &&
           url.port(443) == 443 &&
           (host == u"ttvnw.net" || host.endsWith(u".ttvnw.net") ||
            host.endsWith(u".twitchcdn.net") ||
            host.endsWith(u".cloudfront.net"));
}

QStringList playlistLines(const QString &playlist)
{
    QStringList lines;
    for (const auto &line : playlist.split(u'\n'))
    {
        if (const auto trimmed = line.trimmed(); !trimmed.isEmpty())
        {
            lines.append(trimmed);
        }
    }
    if (lines.isEmpty() || lines.first() != u"#EXTM3U")
    {
        return {};
    }
    return lines;
}

/// Whether there's enough time left until the event ends
bool feasible(const FarmBadge &badge, const FarmState &state,
              const std::optional<FarmProgress> &progress, qint64 opensAt,
              qint64 now)
{
    const auto left = [&](int minutes) {
        return std::max(0, state.requiredMinutes - minutes) * MINUTE_MS;
    };
    if (state.days == 0)
    {
        return now + left(state.minutes) + FINISH_MARGIN_MS <= badge.endsAt;
    }

    const int remaining = state.days - state.completedDays;
    const auto start = opensAt > 0 ? opensAt : now;
    const bool open =
        opensAt == 0 && progress && progress->windowEndsAt > now;
    qint64 end = 0;
    if (remaining > 1)
    {
        // The next day starts when the current one ends.
        const auto next = open ? progress->windowEndsAt : start + DAY_MS;
        end = next + ((remaining - 2) * DAY_MS) + left(0);
    }
    else
    {
        end = start + left(open ? state.minutes : 0);
    }
    return end + FINISH_MARGIN_MS <= badge.endsAt;
}

QString plural(int count, const QString &word)
{
    return QString::number(count) % u' ' % word %
           (count == 1 ? u""_s : u"s"_s);
}

}  // namespace

int FarmState::totalRequired() const
{
    return this->requiredMinutes * std::max(1, this->days);
}

int FarmState::totalWatched() const
{
    const int before = this->completedDays * this->requiredMinutes;
    // A completed day may still show its minutes.
    const int watched = this->minutes < this->requiredMinutes
                            ? before + this->minutes
                            : std::max(before, this->minutes);
    return std::clamp(watched, 0, this->totalRequired());
}

std::optional<std::vector<FarmBadge>> parseFarmCatalog(const QJsonObject &root,
                                                       qint64 now)
{
    const auto events = root["data"_L1].toArray();
    if (events.isEmpty())
    {
        return {};
    }

    std::vector<FarmBadge> badges;
    QHash<QString, QSet<QString>> nameOwners;
    for (const auto &eventValue : events)
    {
        const auto event = eventValue.toObject();
        for (const auto &entry : event["twitch_global_badges"_L1].toArray())
        {
            const auto current = entry["current"_L1].toObject();
            const auto version = current["version"_L1].toObject();
            const auto key =
                badgeKey(current["set_id"_L1].toString(), version["id"_L1]);
            for (const auto &name : rewardNames(version["title"_L1].toString()))
            {
                nameOwners[name].insert(key);
            }

            for (const auto &availability : entry["availability"_L1].toArray())
            {
                auto badge = parseAvailability(event, current,
                                               availability.toObject(), now);
                if (!badge)
                {
                    continue;
                }
                const auto existing =
                    std::ranges::find(badges, badge->key, &FarmBadge::key);
                if (existing == badges.end())
                {
                    badges.push_back(std::move(*badge));
                    continue;
                }
                // Prefer what's running, then what needs less time.
                const auto rank = [now](const FarmBadge &b) {
                    return std::tuple(b.startsAt > now,
                                      b.minutes * std::max(1, b.days),
                                      b.endsAt);
                };
                if (rank(*badge) < rank(*existing))
                {
                    *existing = std::move(*badge);
                }
            }
        }
    }

    // A name that several badges share can't identify a reward.
    for (auto &badge : badges)
    {
        badge.rewardNames.removeIf([&](const QString &name) {
            return nameOwners.value(name).size() > 1;
        });
    }
    return badges;
}

std::optional<FarmProgress> dailyFarmProgress(const QJsonObject &group,
                                              const QString &key, qint64 now)
{
    const auto criteria = group["progressCriteria"_L1].toObject();
    const auto requirements = criteria["requirements"_L1].toObject();
    const auto repeat = criteria["repeatableConfig"_L1].toObject();
    const auto minutes = requirements["minutesWatched"_L1].toInt();
    const auto times = repeat["repeatableTimes"_L1].toInt();
    const auto allRepeats = repeat["shouldCompleteAllRepeatsToEarn"_L1];
    const auto badges = groupBadges(group);
    const auto index = static_cast<int>(badges.indexOf(key));

    if (index < 0 || criteria["requirementType"_L1].toString() != u"WATCH" ||
        requirements["subs"_L1].toInt() > 0 ||
        requirements["turboSubs"_L1].toInt() > 0 || minutes <= 0 ||
        times <= 0 || repeat["resetIntervalSeconds"_L1].toInt() != DAY_SECONDS)
    {
        return {};
    }

    // A pool either grants a badge per day or its only one at the end.
    const bool perDay =
        group["rewards"_L1].toArray().first()["distributionType"_L1] ==
            u"POOL"_s &&
        allRepeats.isBool() && !allRepeats.toBool();
    if (perDay ? badges.size() != times
               : (!allRepeats.toBool() || badges.size() != 1))
    {
        return {};
    }

    const auto self = group["self"_L1].toObject();
    const auto status = self["status"_L1].toString();
    static const QStringList usable{u"IN_PROGRESS"_s, u"CLAIMABLE"_s,
                                    u"CLAIMED"_s, u"FULFILLED"_s};
    const auto grants = self["grantCount"_L1].toInt(-1);
    if (!self["hasPreconditionsMet"_L1].toBool() || !usable.contains(status) ||
        grants < 0 || grants > times)
    {
        return {};
    }

    FarmProgress progress;
    progress.rewardId = group["id"_L1].toString();
    progress.track = group["track"_L1].toString();
    progress.lane = group["lane"_L1].toString();
    progress.requiredMinutes = minutes;
    progress.days = perDay ? index + 1 : times;
    progress.completedDays = std::min(grants, progress.days);
    const auto window = self["currentWindow"_L1];
    progress.windowStartsAt = parseTime(window["startedAt"_L1]);
    progress.windowEndsAt = parseTime(window["expiresAt"_L1]);
    progress.nextEligibleAt = parseTime(self["nextEligibleAt"_L1]);
    // Minutes outside of a window belong to a finished day.
    progress.minutes =
        progress.windowEndsAt > now
            ? std::max(0, self["currentMinutesWatched"_L1].toInt())
            : 0;
    progress.finished = progress.completedDays >= progress.days ||
                        status == u"CLAIMED" || status == u"FULFILLED" ||
                        (!perDay && self["earnedReward"_L1].isObject());
    return progress;
}

std::optional<FarmProgress> findDailyReward(const QString &key,
                                            const QJsonArray &campaigns,
                                            qint64 now)
{
    for (const auto &value : campaigns)
    {
        const auto campaign = value.toObject();
        if (!campaignRuns(campaign, now))
        {
            continue;
        }
        for (const auto &group : campaign["rewardGroups"_L1].toArray())
        {
            if (auto progress = dailyFarmProgress(group.toObject(), key, now))
            {
                progress->campaignId = campaign["id"_L1].toString();
                return progress;
            }
        }
    }
    return {};
}

std::optional<FarmProgress> findFarmProgress(const FarmBadge &badge,
                                             const QJsonArray &campaigns,
                                             qint64 now)
{
    if (badge.days > 0)
    {
        return findDailyReward(badge.key, campaigns, now);
    }

    std::vector<Match> matches;
    for (const auto &value : campaigns)
    {
        const auto campaign = value.toObject();
        for (const auto &item : campaign["timeBasedDrops"_L1].toArray())
        {
            const auto drop = item.toObject();
            const auto self = drop["self"_L1];
            if (dropMatches(badge, campaign, drop, now) &&
                (self["currentMinutesWatched"_L1].toInt() > 0 ||
                 self["isClaimed"_L1].toBool()))
            {
                matches.emplace_back(campaign, drop);
            }
        }
    }
    const auto match = pickDrop(badge, matches);
    if (!match)
    {
        return {};
    }

    const auto &[campaign, drop] = *match;
    FarmProgress progress;
    progress.campaignId = campaign["id"_L1].toString();
    progress.rewardId = drop["id"_L1].toString();
    progress.requiredMinutes = drop["requiredMinutesWatched"_L1].toInt();
    progress.minutes = drop["self"_L1]["currentMinutesWatched"_L1].toInt();
    progress.finished = drop["self"_L1]["isClaimed"_L1].toBool() ||
                        progress.minutes >= progress.requiredMinutes;
    return progress;
}

bool streamHasFarmDrop(const FarmBadge &badge, const FarmStream &stream,
                       const QJsonArray &listed, const QJsonArray &inventory,
                       qint64 now)
{
    std::vector<Match> matches;
    QSet<QString> seen;
    const auto add = [&](const QJsonObject &campaign) {
        const auto id = campaign["id"_L1].toString();
        const auto game = campaign["game"_L1]["id"_L1].toString();
        if (seen.contains(id) ||
            (!game.isEmpty() && game != stream.categoryId &&
             !SPECIAL_EVENTS.contains(game)))
        {
            return;
        }
        seen.insert(id);
        for (const auto &drop : campaign["timeBasedDrops"_L1].toArray())
        {
            if (dropMatches(badge, campaign, drop.toObject(), now))
            {
                matches.emplace_back(campaign, drop.toObject());
            }
        }
    };

    for (const auto &campaign : listed)
    {
        add(campaign.toObject());
    }
    // Channels only list one campaign, so also look at the started ones.
    for (const auto &value : inventory)
    {
        const auto campaign = value.toObject();
        const auto allowed = campaign["allow"_L1]["channels"_L1];
        if (!allowed.isArray() ||
            anyOf(allowed.toArray(), [&](const auto &c) {
                return c["id"_L1].toString() == stream.channelId;
            }))
        {
            add(campaign);
        }
    }
    return pickDrop(badge, matches).has_value();
}

qint64 farmOpensAt(const FarmProgress &progress, qint64 doneWindow, qint64 now)
{
    if (progress.days == 0 || progress.finished)
    {
        return 0;
    }
    if (progress.windowStartsAt > now)
    {
        return progress.windowStartsAt;
    }
    if (progress.nextEligibleAt > now)
    {
        return progress.nextEligibleAt;
    }
    if (progress.windowEndsAt > now &&
        (progress.windowEndsAt == doneWindow ||
         progress.minutes >= progress.requiredMinutes))
    {
        return progress.windowEndsAt;
    }
    return 0;
}

FarmState evaluateFarmBadge(const FarmBadge &badge, const QSet<QString> &owned,
                            const QJsonArray &campaigns, qint64 doneWindow,
                            qint64 now)
{
    FarmState state;
    state.requiredMinutes = badge.minutes;
    state.days = badge.days;

    if (owned.contains(badge.key))
    {
        state.status = FarmStatus::Owned;
        state.minutes = state.requiredMinutes;
        state.completedDays = state.days;
        return state;
    }
    if (now >= badge.endsAt)
    {
        state.status = FarmStatus::TooLate;
        return state;
    }

    const auto progress = findFarmProgress(badge, campaigns, now);
    if (progress)
    {
        state.minutes = progress->minutes;
        state.requiredMinutes = progress->requiredMinutes;
        state.days = progress->days;
        state.completedDays = progress->completedDays;
        state.started = progress->minutes > 0 || progress->completedDays > 0;
    }
    else
    {
        const bool unlocked =
            std::ranges::all_of(badge.unlocks, [&](const QStringList &any) {
                return std::ranges::any_of(any, [&](const QString &key) {
                    return owned.contains(key);
                });
            });
        const bool rejected = anyOf(campaigns, [&](const auto &campaign) {
            return anyOf(campaign["rewardGroups"_L1].toArray(),
                         [&](const auto &group) {
                             return groupBadges(group.toObject())
                                 .contains(badge.key);
                         });
        });
        if (!unlocked)
        {
            state.reason = u"Needs an earlier badge first"_s;
        }
        else if (badge.needsSubscription)
        {
            state.reason = u"Needs a sub or a gifted sub first"_s;
        }
        else if (rejected && now >= badge.startsAt)
        {
            state.reason = u"Twitch doesn't let you earn it yet"_s;
        }
        if (!state.reason.isEmpty())
        {
            state.status = FarmStatus::Locked;
            return state;
        }
    }

    if (now < badge.startsAt)
    {
        state.status = FarmStatus::Upcoming;
        state.until = badge.startsAt;
        return state;
    }
    if (progress && progress->finished)
    {
        state.status = FarmStatus::Finishing;
        state.completedDays = state.days;
        state.minutes = state.requiredMinutes;
        return state;
    }

    const auto opensAt =
        progress ? farmOpensAt(*progress, doneWindow, now) : qint64{0};
    const bool stageMissed =
        std::ranges::any_of(badge.stages, [&](const FarmBadge::Stage &stage) {
            return now >= stage.endsAt && state.completedDays < stage.days;
        });
    if (stageMissed || !feasible(badge, state, progress, opensAt, now))
    {
        state.status = FarmStatus::TooLate;
    }
    else if (opensAt > 0)
    {
        state.status = FarmStatus::WaitingForDay;
        state.until = opensAt;
    }
    return state;
}

bool farmBefore(const FarmBadge &a, const FarmState &stateA, const FarmBadge &b,
                const FarmState &stateB)
{
    const auto rank = [](const FarmBadge &badge, const FarmState &state) {
        return std::tuple(!state.started,
                          state.requiredMinutes - state.minutes,
                          state.days - state.completedDays, badge.endsAt,
                          badge.key);
    };
    return rank(a, stateA) < rank(b, stateB);
}

QString farmText(const FarmState &state)
{
    const auto when = [&] {
        return QLocale().toString(
            QDateTime::fromMSecsSinceEpoch(state.until),
            u"d MMM, hh:mm"_s);
    };
    const int today = std::max(0, state.requiredMinutes - state.minutes);

    switch (state.status)
    {
        case FarmStatus::Ready:
            if (state.days > 1)
            {
                return u"Day %1 of %2, %3 left today"_s
                    .arg(std::min(state.completedDays + 1, state.days))
                    .arg(state.days)
                    .arg(plural(today, u"minute"_s));
            }
            return plural(today, u"minute"_s) % u" left";
        case FarmStatus::WaitingForDay:
            return u"%1 of %2 days done, continues %3"_s
                .arg(state.completedDays)
                .arg(state.days)
                .arg(when());
        case FarmStatus::Finishing:
            return u"Watched, waiting for Twitch to give you the badge"_s;
        case FarmStatus::Upcoming:
            return u"Starts "_s % when();
        case FarmStatus::Locked:
            return state.reason;
        case FarmStatus::TooLate:
            return u"Not enough time left"_s;
        case FarmStatus::Owned:
            return u"Done"_s;
    }
    return {};
}

QUrl farmVariant(const QString &playlist, const QUrl &base)
{
    static const QRegularExpression bandwidth(u"[:,]BANDWIDTH=(\\d+)"_s);
    static const QRegularExpression video(
        u"RESOLUTION=|CODECS=\"[^\"]*(avc|hvc|hev|av01)"_s);

    const auto lines = playlistLines(playlist);
    QUrl best;
    auto bestBandwidth = std::numeric_limits<qint64>::max();
    for (qsizetype i = 0; i + 1 < lines.size(); i++)
    {
        const auto &info = lines[i];
        if (!info.startsWith(u"#EXT-X-STREAM-INF:") || !info.contains(video) ||
            lines[i + 1].startsWith(u'#'))
        {
            continue;
        }
        const auto value = bandwidth.match(info).captured(1).toLongLong();
        const auto url = base.resolved(QUrl(lines[i + 1]));
        if (value > 0 && value < bestBandwidth && isVideoHost(url))
        {
            bestBandwidth = value;
            best = url;
        }
    }
    return best;
}

std::vector<QUrl> farmSegments(const QString &playlist, const QUrl &base)
{
    const auto lines = playlistLines(playlist);
    if (lines.contains(u"#EXT-X-ENDLIST"_s))
    {
        return {};
    }

    std::vector<QUrl> segments;
    for (qsizetype i = 0; i + 1 < lines.size(); i++)
    {
        if (!lines[i].startsWith(u"#EXTINF:") || lines[i + 1].startsWith(u'#'))
        {
            continue;
        }
        const auto url = base.resolved(QUrl(lines[i + 1]));
        if (isVideoHost(url) &&
            std::ranges::find(segments, url) == segments.end())
        {
            segments.push_back(url);
        }
    }
    return segments;
}

}  // namespace chatterino::satorino

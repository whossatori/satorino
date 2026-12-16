#include "util/BadgeRegistry.hpp"

#include "messages/Emote.hpp"
#include "providers/seventv/eventapi/Dispatch.hpp"
#include "util/Variant.hpp"

#include <QJsonArray>
#include <QUrl>
#include <QUrlQuery>

namespace {

void clearIfEquals(auto &map, auto &&key, const auto &expectedID)
{
    const auto it = map.find(std::forward<decltype(key)>(key));
    if (it != map.end() && it->second->id.string == expectedID)
    {
        map.erase(it);
    }
}

}  // namespace

namespace chatterino {

std::optional<EmotePtr> BadgeRegistry::getBadge(const UserId &id) const
{
    std::shared_lock lock(this->mutex_);

    auto it = this->badgeMap_.find(id.string);
    if (it != this->badgeMap_.end())
    {
        return it->second;
    }
    return std::nullopt;
}

std::optional<EmotePtr> BadgeRegistry::getKickBadge(uint64_t id) const
{
    std::shared_lock lock(this->mutex_);

    auto it = this->kickBadgeMap_.find(id);
    if (it != this->kickBadgeMap_.end())
    {
        return it->second;
    }
    return std::nullopt;
}

void BadgeRegistry::assignBadgeToUser(const QString &badgeID,
                                      const UserId &userID)
{
    const std::unique_lock lock(this->mutex_);

    const auto badgeIt = this->knownBadges_.find(badgeID);
    if (badgeIt != this->knownBadges_.end())
    {
        this->badgeMap_[userID.string] = badgeIt->second;
    }
}

void BadgeRegistry::assignBadgeToUsers(
    const QString &badgeID, std::span<const seventv::eventapi::User> users)
{
    const std::unique_lock lock(this->mutex_);

    const auto badgeIt = this->knownBadges_.find(badgeID);
    // satorino: only channel entitlements can arrive before the badge.
    const bool known = badgeIt != this->knownBadges_.end();
    const auto now = known ? 0 : seventv::loadTimeMs();
    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           this->pendingTwitch_.record(u.id, badgeID, known, now);
                           if (known)
                           {
                               auto &slot = this->badgeMap_[u.id];
                               if (slot != badgeIt->second)
                               {
                                   slot = badgeIt->second;
                                   this->badgeAssigned();
                               }
                           }
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           this->pendingKick_.record(u.id, badgeID, known, now);
                           if (known)
                           {
                               auto &slot = this->kickBadgeMap_[u.id];
                               if (slot != badgeIt->second)
                               {
                                   slot = badgeIt->second;
                                   this->badgeAssigned();
                               }
                           }
                       },
                   },
                   user);
    }
}

void BadgeRegistry::clearBadgeFromUser(const QString &badgeID,
                                       const UserId &userID)
{
    const std::unique_lock lock(this->mutex_);

    clearIfEquals(this->badgeMap_, userID.string, badgeID);
}

void BadgeRegistry::clearBadgeFromUsers(
    const QString &badgeID, std::span<const seventv::eventapi::User> users)
{
    const std::unique_lock lock(this->mutex_);

    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           this->pendingTwitch_.cancel(u.id, badgeID);
                           clearIfEquals(this->badgeMap_, u.id, badgeID);
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           this->pendingKick_.cancel(u.id, badgeID);
                           clearIfEquals(this->kickBadgeMap_, u.id, badgeID);
                       },
                   },
                   user);
    }
}

QString BadgeRegistry::registerBadge(const QJsonObject &badgeJson)
{
    const auto badgeID = this->idForBadge(badgeJson);

    const std::unique_lock lock(this->mutex_);

    if (this->knownBadges_.contains(badgeID))
    {
        return badgeID;
    }

    auto emote = this->createBadge(badgeID, badgeJson);
    if (!emote)
    {
        return badgeID;
    }

    this->knownBadges_[badgeID] = emote;
    this->pendingTwitch_.resolve(badgeID, [&](const QString &user) {
        this->badgeMap_[user] = emote;
        this->badgeAssigned();
    });
    this->pendingKick_.resolve(badgeID, [&](uint64_t user) {
        this->kickBadgeMap_[user] = emote;
        this->badgeAssigned();
    });
    return badgeID;
}

int BadgeRegistry::overdue(qint64 now) const
{
    std::shared_lock lock(this->mutex_);
    return this->pendingTwitch_.overdue(now) + this->pendingKick_.overdue(now);
}

}  // namespace chatterino

#pragma once

#include "util/BadgeRegistry.hpp"

#include <QJsonObject>

#include <atomic>
#include <memory>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

class SeventvBadges : public BadgeRegistry
{
public:
    SeventvBadges() = default;

    // satorino: published on the GUI thread after a burst of grants.
    unsigned revision() const
    {
        return this->revision_;
    }

private:
    std::atomic_bool queued_{false};
    unsigned revision_ = 1;
    void badgeAssigned() override;

protected:
    QString idForBadge(const QJsonObject &badgeJson) const override;
    EmotePtr createBadge(const QString &id,
                         const QJsonObject &badgeJson) const override;
};

}  // namespace chatterino

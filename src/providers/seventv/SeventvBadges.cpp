#include "providers/seventv/SeventvBadges.hpp"

#include "Application.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "providers/seventv/SeventvEmotes.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QCoreApplication>
#include <QTimer>

namespace chatterino {

// satorino: never enter layout under the registry mutex.
void SeventvBadges::badgeAssigned()
{
    if (qApp && !this->queued_.exchange(true))
    {
        QTimer::singleShot(100, qApp, [] {
            if (auto *app = tryGetApp(); app && !isAppAboutToQuit())
            {
                auto *provider = app->getSeventvBadges();
                provider->queued_ = false;
                ++provider->revision_;
                app->getWindows()->layoutChannelViews();
            }
        });
    }
}

QString SeventvBadges::idForBadge(const QJsonObject &badgeJson) const
{
    return badgeJson["id"].toString();
}

EmotePtr SeventvBadges::createBadge(const QString &id,
                                    const QJsonObject &badgeJson) const
{
    auto emote = Emote{

        .name = EmoteName{u"7tv:" % badgeJson["name"].toString()},
        .images = SeventvEmotes::createImageSet(
            badgeJson, !getSettings()->animateSevenTVBadges),
        .tooltip = Tooltip{badgeJson["tooltip"].toString()},
        .homePage = Url{},
        .id = EmoteId{id},
    };

    for (const auto &image : {emote.images.getImage1(), emote.images.getImage2(),
                              emote.images.getImage3(), emote.images.getImage4()})
    {
        image->enableCosmeticRetries();
    }
    if (emote.images.getImage1()->url().string.isEmpty())
    {
        return nullptr;
    }

    return std::make_shared<const Emote>(std::move(emote));
}

}  // namespace chatterino

#include "providers/seventv/SeventvPaints.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "messages/Image.hpp"
#include "providers/seventv/eventapi/Dispatch.hpp"
#include "providers/seventv/paints/LinearGradientPaint.hpp"
#include "providers/seventv/paints/PaintDropShadow.hpp"
#include "providers/seventv/paints/RadialGradientPaint.hpp"
#include "providers/seventv/paints/UrlPaint.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "util/DebugCount.hpp"
#include "util/PostToThread.hpp"
#include "util/Variant.hpp"

#include <QJsonObject>
#include <QRegularExpression>
#include <QUrlQuery>

#include <chrono>

namespace {
using namespace chatterino;
using namespace Qt::Literals::StringLiterals;

constexpr std::chrono::minutes SEVENTV_PAINT_FRAME_CACHE_LIFETIME{4};

QColor rgbaToQColor(const uint32_t color)
{
    auto red = (int)((color >> 24) & 0xFF);
    auto green = (int)((color >> 16) & 0xFF);
    auto blue = (int)((color >> 8) & 0xFF);
    auto alpha = (int)(color & 0xFF);

    return {red, green, blue, alpha};
}

std::optional<QColor> parsePaintColor(const QJsonValue &color)
{
    if (color.isNull())
    {
        return std::nullopt;
    }

    return rgbaToQColor(color.toInt());
}

QGradientStops parsePaintStops(const QJsonArray &stops)
{
    QGradientStops parsedStops;
    double lastStop = -1;

    for (const auto stop : stops)
    {
        const auto stopObject = stop.toObject();

        const auto rgbaColor = stopObject["color"].toInt();
        auto position = stopObject["at"].toDouble();

        if (position <= lastStop)
        {
            position = lastStop + 0.0000001;
        }

        lastStop = position;
        parsedStops.append(QGradientStop(position, rgbaToQColor(rgbaColor)));
    }

    return parsedStops;
}

std::vector<PaintDropShadow> parseDropShadows(const QJsonArray &dropShadows)
{
    std::vector<PaintDropShadow> parsedDropShadows;

    for (const auto shadow : dropShadows)
    {
        const auto shadowObject = shadow.toObject();

        const auto xOffset = shadowObject["x_offset"].toDouble();
        const auto yOffset = shadowObject["y_offset"].toDouble();
        const auto radius = shadowObject["radius"].toDouble();
        const auto rgbaColor = shadowObject["color"].toInt();

        parsedDropShadows.emplace_back(xOffset, yOffset, radius,
                                       rgbaToQColor(rgbaColor));
    }

    return parsedDropShadows;
}

std::optional<std::shared_ptr<Paint>> parsePaint(const QJsonObject &paintJson)
{
    const QString name = paintJson["name"].toString();
    const QString id = paintJson["id"].toString();

    const auto color = parsePaintColor(paintJson["color"]);
    const bool repeat = paintJson["repeat"].toBool();
    const float angle = (float)paintJson["angle"].toDouble();

    const QGradientStops stops = parsePaintStops(paintJson["stops"].toArray());

    const auto shadows = parseDropShadows(paintJson["shadows"].toArray());

    const QString function = paintJson["function"].toString();
    if (function == "LINEAR_GRADIENT" || function == "linear-gradient")
    {
        return std::make_shared<LinearGradientPaint>(name, id, color, stops,
                                                     repeat, angle, shadows);
    }

    if (function == "RADIAL_GRADIENT" || function == "radial-gradient")
    {
        return std::make_shared<RadialGradientPaint>(name, id, stops, repeat,
                                                     shadows);
    }

    if (function == "URL" || function == "url")
    {
        const QString url = paintJson["image_url"].toString();
        const ImagePtr image = Image::fromUrl({url}, 1);
        if (image == nullptr)
        {
            return std::nullopt;
        }
        image->enableCosmeticRetries();  // satorino: transient download errors
        image->setFrameCacheLifetime(SEVENTV_PAINT_FRAME_CACHE_LIFETIME);

        return std::make_shared<UrlPaint>(name, id, image, shadows);
    }

    return std::nullopt;
}

}  // namespace

namespace chatterino {

SeventvPaints::SeventvPaints()
{
    this->updateHiddenPaints();
    this->signalHolder_.managedConnect(
        getSettings()->hiddenSevenTVPaints.delayedItemsChanged, [this] {
            this->updateHiddenPaints();
        });
}

std::shared_ptr<Paint> SeventvPaints::getPaint(const QString &userName,
                                               bool kick,
                                               bool includeHidden) const
{
    std::shared_lock lock(this->mutex_);

    const auto &map = kick ? this->kickPaintMap_ : this->twitchPaintMap_;
    const auto it = map.find(userName);
    if (it == map.end())
    {
        return nullptr;
    }

    if (!includeHidden && this->hiddenPaintIDs_.contains(it->second->id))
    {
        return nullptr;
    }

    return it->second;
}

QString SeventvPaints::normalizePaintID(const QString &input)
{
    // 7TV IDs are ULIDs: 26 characters of Crockford base 32.
    static const QRegularExpression pattern(
        u"\\b[0-7][0-9A-HJKMNP-TV-Z]{25}\\b"_s,
        QRegularExpression::CaseInsensitiveOption);
    return pattern.match(input).captured().toUpper();
}

std::shared_ptr<Paint> SeventvPaints::findPaint(const QString &paintID) const
{
    std::shared_lock lock(this->mutex_);

    const auto it = this->knownPaints_.find(paintID);
    return it == this->knownPaints_.end() ? nullptr : it->second;
}

void SeventvPaints::fetchPaint(const QString &paintID)
{
    // The v3 API answers in the same format as the event API's definitions.
    const QJsonObject payload{
        {"query",
         u"query SatorinoPaint($list: [ObjectID!]) { cosmetics(list: $list) "
         "{ paints { id name function color angle image_url repeat "
         "stops { at color } "
         "shadows { x_offset y_offset radius color } } } }"_s},
        {"variables", QJsonObject{{"list", QJsonArray{paintID}}}},
    };
    NetworkRequest("https://7tv.io/v3/gql", NetworkRequestType::Post)
        .timeout(30000)
        .json(payload)
        .onSuccess([paintID](const NetworkResult &result) {
            auto *app = tryGetApp();
            if (!app)
            {
                return;
            }
            const auto paints = result.parseJson()
                                    .value("data")
                                    .toObject()
                                    .value("cosmetics")
                                    .toObject()
                                    .value("paints")
                                    .toArray();
            for (const auto &value : paints)
            {
                const auto paint = value.toObject();
                if (paint["id"].toString() == paintID)
                {
                    app->getSeventvPaints()->addPaint(paint);
                    app->getSeventvPaints()->paintsChanged.invoke();
                }
            }
        })
        .execute();
}

bool SeventvPaints::isPaintHidden(const QString &paintID) const
{
    std::shared_lock lock(this->mutex_);

    return this->hiddenPaintIDs_.contains(paintID);
}

void SeventvPaints::hidePaint(const QString &paintID, const QString &paintName)
{
    if (paintID.isEmpty())
    {
        return;
    }

    // Check the vector itself: hiddenPaintIDs_ only catches up once
    // delayedItemsChanged fires.
    auto &hidden = getSettings()->hiddenSevenTVPaints;
    for (const auto &paint : hidden.raw())
    {
        if (paint.id == paintID)
        {
            return;
        }
    }

    hidden.append({
        .id = paintID,
        .name = paintName,
    });
}

void SeventvPaints::unhidePaint(const QString &paintID)
{
    auto &hidden = getSettings()->hiddenSevenTVPaints;
    // Walk backwards so duplicates (e.g. from a hand-edited settings file) are
    // all removed.
    for (auto i = static_cast<int>(hidden.raw().size()) - 1; i >= 0; i--)
    {
        if (hidden.raw()[i].id == paintID)
        {
            hidden.removeAt(i);
        }
    }
}

void SeventvPaints::updateHiddenPaints()
{
    std::unordered_set<QString> ids;
    for (const auto &paint : *getSettings()->hiddenSevenTVPaints.readOnly())
    {
        ids.insert(paint.id);
    }

    {
        std::unique_lock lock(this->mutex_);
        if (ids == this->hiddenPaintIDs_)
        {
            return;
        }
        this->hiddenPaintIDs_ = std::move(ids);
    }

    // Deferred since this also runs while Application is being constructed.
    postToThread([] {
        getApp()->getWindows()->invalidateChannelViewBuffers();
    });
}

void SeventvPaints::addPaint(const QJsonObject &paintJson)
{
    const auto paintID = paintJson["id"].toString();

    std::unique_lock lock(this->mutex_);

    if (this->knownPaints_.contains(paintID))
    {
        return;
    }

    std::optional<std::shared_ptr<Paint>> paint = parsePaint(paintJson);
    if (!paint)
    {
        return;
    }

    DebugCount::increase(DebugObject::SeventvPaints);
    this->knownPaints_[paintID] = *paint;

    // satorino: replay only still-current assignments across all sockets.
    bool changed = false;
    auto replay = [&](auto &pending, auto &map) {
        pending.resolve(paintID, [&](const QString &name) {
            if (map.insert_or_assign(name, *paint).second)
            {
                DebugCount::increase(DebugObject::SeventvPaintAssignments);
            }
            changed = true;
        });
    };
    replay(this->pendingTwitch_, this->twitchPaintMap_);
    replay(this->pendingKick_, this->kickPaintMap_);
    lock.unlock();
    if (changed)
    {
        postToThread([] {
            if (auto *app = tryGetApp())
            {
                app->getWindows()->invalidateChannelViewBuffers();
                app->getSeventvPaints()->paintsChanged.invoke();
            }
        });
    }
}

int SeventvPaints::overdue(qint64 now) const
{
    std::shared_lock lock(this->mutex_);
    return this->pendingTwitch_.overdue(now) + this->pendingKick_.overdue(now);
}

void SeventvPaints::assignPaintToUsers(
    const QString &paintID, std::span<const seventv::eventapi::User> users)
{
    std::unique_lock lock(this->mutex_);

    const auto paintIt = this->knownPaints_.find(paintID);
    const bool known = paintIt != this->knownPaints_.end();
    const auto now = known ? 0 : seventv::loadTimeMs();

    bool changed = false;
    int64_t nAdded = 0;
    auto addToMap = [&](auto &map, auto &pending, const QString &username) {
        pending.record(username, paintID, known, now);
        if (!known)
        {
            return;
        }
        auto it = map.find(username);
        if (it == map.end())
        {
            map.emplace(username, paintIt->second);
            changed = true;
            nAdded++;
        }
        else if (it->second != paintIt->second)
        {
            it->second = paintIt->second;
            changed = true;
        }
    };
    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           addToMap(this->twitchPaintMap_, this->pendingTwitch_,
                                    u.userName.toLower());
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           addToMap(this->kickPaintMap_, this->pendingKick_, u.userName);
                       },
                   },
                   user);
    }

    if (nAdded > 0)
    {
        DebugCount::increase(DebugObject::SeventvPaintAssignments, nAdded);
    }

    if (changed)
    {
        postToThread([] {
            getApp()->getWindows()->invalidateChannelViewBuffers();
            // satorino: the title may be showing this paint
            getApp()->getSeventvPaints()->paintsChanged.invoke();
        });
    }
}

void SeventvPaints::clearPaintFromUsers(
    const QString &paintID, std::span<const seventv::eventapi::User> users)
{
    std::unique_lock lock(this->mutex_);

    int64_t nRemoved = 0;
    auto removeFromMap = [&](auto &map, auto &pending, const QString &username) {
        pending.cancel(username, paintID);
        const auto it = map.find(username);
        if (it != map.end() && it->second->id == paintID)
        {
            map.erase(it);
            nRemoved++;
        }
    };
    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           removeFromMap(this->twitchPaintMap_, this->pendingTwitch_,
                                      u.userName.toLower());
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           removeFromMap(this->kickPaintMap_, this->pendingKick_, u.userName);
                       },
                   },
                   user);
    }

    if (nRemoved > 0)
    {
        DebugCount::decrease(DebugObject::SeventvPaintAssignments, nRemoved);
        postToThread([] {
            getApp()->getWindows()->invalidateChannelViewBuffers();
            // satorino: the title may be showing this paint
            getApp()->getSeventvPaints()->paintsChanged.invoke();
        });
    }
}

}  // namespace chatterino

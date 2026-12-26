// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/highlights/MentionTabData.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStringBuilder>
#include <QUuid>

#include <algorithm>

namespace chatterino::satorino {

namespace {

constexpr qsizetype MAX_NAME_LENGTH = 50;
constexpr qsizetype MAX_SOURCES = 512;

bool validId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 32 &&
           std::ranges::all_of(id, [](QChar c) {
               return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9');
           });
}

}  // namespace

QString mentionTabId()
{
    return QUuid::createUuid().toString(QUuid::Id128).left(12);
}

QString mentionTabChannelName(const QString &id)
{
    return MENTION_TAB_PREFIX % id;
}

QString mentionTabIdFromChannel(const QString &channelName)
{
    if (!channelName.startsWith(MENTION_TAB_PREFIX))
    {
        return {};
    }
    auto id = channelName.sliced(MENTION_TAB_PREFIX.size());
    return validId(id) ? id : QString{};
}

QVector<MentionTab> parseMentionTabs(const QString &json)
{
    QVector<MentionTab> tabs;
    QSet<QString> seen;
    const auto array = QJsonDocument::fromJson(json.toUtf8()).array();
    for (const auto &value : array)
    {
        const auto obj = value.toObject();
        MentionTab tab{
            .id = obj.value("id").toString(),
            .name = obj.value("name").toString().trimmed().left(
                MAX_NAME_LENGTH),
            .sources = {},
        };
        if (!validId(tab.id) || tab.name.isEmpty() || seen.contains(tab.id))
        {
            continue;
        }
        const auto sources = obj.value("sources").toArray();
        for (const auto &source : sources)
        {
            const auto text = source.toString();
            if (!text.isEmpty() && tab.sources.size() < MAX_SOURCES)
            {
                tab.sources.push_back(text);
            }
        }
        tab.sources.removeDuplicates();
        seen.insert(tab.id);
        tabs.push_back(std::move(tab));
        if (tabs.size() >= MAX_MENTION_TABS)
        {
            break;
        }
    }
    return tabs;
}

QString serializeMentionTabs(const QVector<MentionTab> &tabs)
{
    if (tabs.isEmpty())
    {
        return {};
    }
    QJsonArray array;
    for (const auto &tab : tabs)
    {
        array.append(QJsonObject{
            {"id", tab.id},
            {"name", tab.name},
            {"sources", QJsonArray::fromStringList(tab.sources)},
        });
    }
    return QString::fromUtf8(
        QJsonDocument(array).toJson(QJsonDocument::Compact));
}

bool isUserMentionSource(QStringView id)
{
    return id == u"yourusername" || id == u"subscribedthread";
}

MentionRoute routeMention(const QStringList &sources, bool showInMentions,
                          const QVector<MentionTab> &tabs,
                          bool onlyUserMentions)
{
    if (tabs.isEmpty())
    {
        return {.mentions = showInMentions, .tabs = {}};
    }

    const bool userMention = sources.contains(USER_MENTION_SOURCE);
    MentionRoute route;
    for (const auto &tab : tabs)
    {
        const bool matches =
            std::ranges::any_of(tab.sources, [&](const QString &source) {
                return sources.contains(source) &&
                       (!userMention || isUserMentionSource(source));
            });
        if (matches)
        {
            route.tabs.push_back(tab.id);
        }
    }
    route.mentions = route.tabs.isEmpty() && showInMentions &&
                     (userMention || !onlyUserMentions);
    return route;
}

}  // namespace chatterino::satorino

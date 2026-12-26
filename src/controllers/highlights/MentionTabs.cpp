// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "controllers/highlights/MentionTabs.hpp"

#include "Application.hpp"
#include "controllers/highlights/HighlightResult.hpp"
#include "controllers/highlights/types/AnyHighlight.hpp"
#include "controllers/highlights/types/Common.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "messages/Message.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/Settings.hpp"

#include <algorithm>
#include <type_traits>
#include <utility>
#include <variant>

namespace chatterino::satorino {

namespace {

const QString REMOVED_TITLE = QStringLiteral("removed mentions tab");

const QVector<MentionTab> &savedTabs()
{
    assertInGuiThread();

    static QString raw;
    static QVector<MentionTab> tabs;
    const auto current = getSettings()->satorinoMentionTabs.getValue();
    if (raw != current)
    {
        raw = current;
        tabs = parseMentionTabs(raw);
    }
    return tabs;
}

QString titleOf(const QString &id)
{
    const auto &tabs = savedTabs();
    const auto it = std::ranges::find(tabs, id, &MentionTab::id);
    return it == tabs.end() ? REMOVED_TITLE : it->name;
}

/// The type for user-defined highlights, or the ID for built-in ones
QString sourceType(const highlights::AnyHighlight &highlight)
{
    return std::visit(
        [](const auto &h) {
            using T = std::decay_t<decltype(h)>;
            if constexpr (requires { T::TYPE; })
            {
                return T::TYPE.toString();
            }
            else
            {
                return T::ID.toString();
            }
        },
        highlight);
}

}  // namespace

MentionTabChannel::MentionTabChannel(const QString &id, QString title)
    : Channel(mentionTabChannelName(id), Channel::Type::TwitchMentions)
    , title_(std::move(title))
{
}

const QString &MentionTabChannel::getDisplayName() const
{
    return this->title_;
}

const QString &MentionTabChannel::getLocalizedName() const
{
    return this->title_;
}

void MentionTabChannel::setTitle(const QString &title)
{
    if (this->title_ != title)
    {
        this->title_ = title;
        this->displayNameChanged.invoke();
    }
}

MentionTabs::MentionTabs()
{
    getSettings()->satorinoMentionTabs.connect(
        [this] {
            this->rename();
        },
        this->connections_, false);
}

ChannelPtr MentionTabs::channel(const QString &channelName)
{
    const auto id = mentionTabIdFromChannel(channelName);
    if (id.isEmpty())
    {
        return nullptr;
    }
    auto &channel = this->channels_[id];
    if (!channel)
    {
        channel = std::make_shared<MentionTabChannel>(id, titleOf(id));
    }
    return channel;
}

std::vector<ChannelPtr> MentionTabs::channels() const
{
    return {this->channels_.begin(), this->channels_.end()};
}

void MentionTabs::rename()
{
    // Listeners may look up channels, so don't iterate over the member.
    const auto channels = this->channels_;
    for (auto it = channels.begin(); it != channels.end(); ++it)
    {
        it.value()->setTitle(titleOf(it.key()));
    }
}

HighlightCheck withMentionSources(HighlightCheck check,
                                  const highlights::AnyHighlight &highlight)
{
    const auto id = highlights::getID(highlight).toString();
    QStringList sources{sourceType(highlight), id};
    sources.removeDuplicates();
    return [check = std::move(check), sources = std::move(sources),
            userMention = isUserMentionSource(id)](
               const HighlightCheckParams &params) {
        auto result = check(params);
        if (result)
        {
            result->sources = sources;
            if (userMention && result->showInMentions)
            {
                result->sources.push_back(USER_MENTION_SOURCE.toString());
            }
        }
        return result;
    };
}

MentionRoute mentionRoute(const Message &message)
{
    const auto *settings = getSettings();
    return routeMention(
        message.highlightSources,
        message.flags.has(MessageFlag::ShowInMentions),
        settings->satorinoMentionTabsEnabled.getValue() ? savedTabs()
                                                        : QVector<MentionTab>{},
        settings->satorinoMentionsOnlyUser.getValue());
}

void publishMention(const MessagePtr &message)
{
    const auto route = mentionRoute(*message);
    auto *twitch = getApp()->getTwitch();
    if (route.mentions)
    {
        twitch->getMentionsChannel()->addMessage(message,
                                                 MessageContext::Original);
    }
    for (const auto &id : route.tabs)
    {
        twitch->getChannelOrEmpty(mentionTabChannelName(id))
            ->addMessage(message, MessageContext::Original);
    }
}

void publishMentionHistory(const std::vector<MessagePtr> &messages)
{
    std::vector<MessagePtr> mentions;
    QHash<QString, std::vector<MessagePtr>> tabs;
    for (const auto &message : messages)
    {
        if (!message->flags.has(MessageFlag::Highlighted))
        {
            continue;
        }
        const auto route = mentionRoute(*message);
        if (route.mentions)
        {
            mentions.push_back(message);
        }
        for (const auto &id : route.tabs)
        {
            tabs[id].push_back(message);
        }
    }

    auto *twitch = getApp()->getTwitch();
    twitch->getMentionsChannel()->fillInMissingMessages(mentions);
    for (auto it = tabs.begin(); it != tabs.end(); ++it)
    {
        twitch->getChannelOrEmpty(mentionTabChannelName(it.key()))
            ->fillInMissingMessages(it.value());
    }
}

}  // namespace chatterino::satorino

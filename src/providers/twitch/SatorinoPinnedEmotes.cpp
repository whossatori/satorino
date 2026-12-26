// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/SatorinoPinnedEmotes.hpp"

#include "debug/AssertInGuiThread.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "util/PostToThread.hpp"
#include "util/RapidjsonHelpers.hpp"

#include <IrcMessage>
#include <QStringList>

#include <tuple>

namespace chatterino::satorino {

namespace {

/// Builds the message from Twitch's pin data and the current emotes.
MessagePtrMut parsePinnedMessage(const TwitchChannel::PinnedMessage &pin,
                                 TwitchChannel *channel)
{
    MessagePtrMut message;
    QString author = pin.authorLogin.isEmpty() ? "Unknown" : pin.authorLogin;

    QStringList tags;
    if (!pin.messageId.isEmpty())
        tags << "id=" + pin.messageId;
    if (!pin.authorId.isEmpty())
        tags << "user-id=" + pin.authorId;
    if (!pin.authorColor.isEmpty())
        tags << "color=" + pin.authorColor;
    if (!pin.authorBadges.isEmpty())
        tags << "badges=" + pin.authorBadges;
    if (!channel->roomId().isEmpty())
        tags << "room-id=" + channel->roomId();
    if (!pin.authorLogin.isEmpty())
        tags << "login=" + pin.authorLogin;
    if (!pin.authorName.isEmpty())
        tags << "display-name=" + pin.authorName;
    if (!pin.emotes.isEmpty())
        tags << "emotes=" + pin.emotes;

    QString tagsStr = tags.isEmpty() ? "" : "@" + tags.join(";") + " ";
    QString fakeIrcData =
        QString("%1:%2!%2@%2.tmi.twitch.tv PRIVMSG #%3 :%4")
            .arg(tagsStr, author, channel->getName(), pin.text);

    auto *fakeMessage =
        Communi::IrcMessage::fromData(fakeIrcData.toUtf8(), nullptr);

    if (fakeMessage && fakeMessage->command() == "PRIVMSG")
    {
        MessageParseArgs args;
        std::tie(message, std::ignore) = MessageBuilder::makeIrcMessage(
            channel, fakeMessage, args, pin.text, 0);
    }

    if (fakeMessage)
    {
        fakeMessage->deleteLater();
    }

    return message;
}

size_t emoteCount(const Message &message)
{
    size_t count = 0;
    for (const auto &element : message.elements)
    {
        if (const auto *layered =
                dynamic_cast<const LayeredEmoteElement *>(element.get()))
        {
            count += layered->getEmotes().size();
        }
        else if (element->getFlags().has(MessageElementFlag::EmoteImage))
        {
            count++;
        }
    }
    return count;
}

}  // namespace

QString pinnedEmotesTag(const rapidjson::Value &content, const QString &text)
{
    if (!content.IsObject() || !content.HasMember("fragments") ||
        !content["fragments"].IsArray())
    {
        return {};
    }

    QStringList emotes;
    QString joined;
    qsizetype position = 0;
    for (const auto &fragment : content["fragments"].GetArray())
    {
        QString fragmentText;
        if (!fragment.IsObject() ||
            !rj::getSafe(fragment, "text", fragmentText))
        {
            return {};
        }
        joined += fragmentText;
        const qsizetype length = fragmentText.toUcs4().size();

        QString id;
        if (length > 0 && fragment.HasMember("content") &&
            fragment["content"].IsObject() &&
            rj::getSafe(fragment["content"], "emoteID", id) && !id.isEmpty())
        {
            emotes.append(QStringLiteral("%1:%2-%3")
                              .arg(id)
                              .arg(position)
                              .arg(position + length - 1));
        }
        position += length;
    }

    // The ranges are only meaningful for the text they were counted in.
    return joined == text ? emotes.join('/') : QString{};
}

MessagePtrMut makePinnedMessage(const TwitchChannel::PinnedMessage &pin,
                                TwitchChannel *channel)
{
    auto message = parsePinnedMessage(pin, channel);
    MessagePtr original;
    if (!pin.messageId.isEmpty())
    {
        original = channel->findMessageByID(pin.messageId);
    }
    // The message in chat keeps cheers and formatting, but may be older than
    // the emotes.
    if (original && (!message || emoteCount(*original) >= emoteCount(*message)))
    {
        return original->clone();
    }
    return message;
}

pajlada::Signals::Signal<QString> &emoteSetChanged()
{
    assertInGuiThread();
    static pajlada::Signals::Signal<QString> changed;
    return changed;
}

void notifyEmoteSetChanged(const QString &roomID)
{
    runInGuiThread([roomID] {
        emoteSetChanged().invoke(roomID);
    });
}

}  // namespace chatterino::satorino

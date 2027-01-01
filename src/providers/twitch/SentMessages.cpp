// SPDX-FileCopyrightText: 2027 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/SentMessages.hpp"

#include <algorithm>
#include <utility>

namespace chatterino::satorino {

void SentMessages::sent(const QString &channel, const QString &text,
                        TimePoint now)
{
    SentMessage message{.channel = channel, .text = text, .sentAt = now};
    if (text.startsWith(u"/me ", Qt::CaseInsensitive) ||
        text.startsWith(u".me ", Qt::CaseInsensitive))
    {
        message.isAction = true;
        message.text = text.mid(4);
    }
    else if (text.startsWith(u'/') || text.startsWith(u'.'))
    {
        // Twitch handles these as commands, so they never appear in chat
        return;
    }
    this->waiting_.push_back(std::move(message));
}

void SentMessages::accepted(const QString &channel,
                            QHash<QString, QString> tags, TimePoint now)
{
    const auto it =
        std::ranges::find_if(this->waiting_, [&](const auto &message) {
            return message.channel == channel && !message.acceptedAt;
        });
    if (it != this->waiting_.end())
    {
        it->acceptedAt = now;
        it->tags = std::move(tags);
    }
}

void SentMessages::refused(const QString &channel)
{
    auto it = std::ranges::find_if(this->waiting_, [&](const auto &message) {
        return message.channel == channel && !message.acceptedAt;
    });
    if (it == this->waiting_.end())
    {
        // Some refused messages get both answers
        it = std::ranges::find(this->waiting_, channel, &SentMessage::channel);
    }
    if (it != this->waiting_.end())
    {
        this->waiting_.erase(it);
    }
}

MessagePtr SentMessages::received(const QString &channel, const QString &id,
                                  const QString &text)
{
    const auto sameID = [&](const SentMessage &message) {
        return message.channel == channel && !id.isEmpty() &&
               message.tags.value("id") == id;
    };
    // Replies come back with a mention in front of the text
    const auto sameText = [&](const SentMessage &message) {
        return message.channel == channel &&
               text.trimmed().endsWith(message.text.trimmed());
    };
    const auto takeCopy = [this](auto it) {
        auto copy = std::move(it->copy);
        this->shown_.erase(it);
        return copy;
    };

    if (const auto it = std::ranges::find_if(this->shown_, sameID);
        it != this->shown_.end())
    {
        return takeCopy(it);
    }

    auto it = std::ranges::find_if(this->waiting_, sameID);
    if (it == this->waiting_.end())
    {
        it = std::ranges::find_if(this->waiting_, sameText);
    }
    if (it == this->waiting_.end() &&
        std::ranges::count(this->waiting_, channel, &SentMessage::channel) == 1)
    {
        // Twitch may have changed the text. Showing a message twice would be
        // worse than not noticing that one is missing.
        it = std::ranges::find(this->waiting_, channel, &SentMessage::channel);
    }
    if (it != this->waiting_.end())
    {
        this->waiting_.erase(it);
        return nullptr;
    }

    if (const auto late = std::ranges::find_if(this->shown_, sameText);
        late != this->shown_.end())
    {
        return takeCopy(late);
    }
    return nullptr;
}

SentMessages::Overdue SentMessages::takeOverdue(TimePoint now)
{
    Overdue overdue;
    std::vector<SentMessage> waiting;
    for (auto &message : this->waiting_)
    {
        if (message.acceptedAt && now - *message.acceptedAt >= ECHO_TIME)
        {
            overdue.notSeen.push_back(std::move(message));
        }
        else if (!message.acceptedAt && now - message.sentAt >= ANSWER_TIME)
        {
            overdue.notAnswered.push_back(std::move(message));
        }
        else
        {
            waiting.push_back(std::move(message));
        }
    }
    this->waiting_ = std::move(waiting);
    std::erase_if(this->shown_, [&](const SentMessage &message) {
        return now - message.sentAt > LATE_TIME;
    });
    return overdue;
}

void SentMessages::shown(SentMessage message, MessagePtr copy)
{
    message.copy = std::move(copy);
    this->shown_.push_back(std::move(message));
}

bool SentMessages::isWaiting() const
{
    return !this->waiting_.empty();
}

void SentMessages::clear()
{
    this->waiting_.clear();
    this->shown_.clear();
}

}  // namespace chatterino::satorino

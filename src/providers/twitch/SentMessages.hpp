// SPDX-FileCopyrightText: 2027 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QHash>
#include <QString>

#include <chrono>
#include <memory>
#include <optional>
#include <vector>

namespace chatterino {

struct Message;
using MessagePtr = std::shared_ptr<const Message>;

}  // namespace chatterino

namespace chatterino::satorino {

/// A message of the current user that Twitch hasn't sent back to us
struct SentMessage {
    using TimePoint = std::chrono::steady_clock::time_point;

    /// Login of the channel
    QString channel;
    /// What others would see, without `/me`
    QString text;
    bool isAction = false;
    TimePoint sentAt;

    /// Set if Twitch answered that it accepted the message
    std::optional<TimePoint> acceptedAt;
    /// Name, color, badges etc. from that answer
    QHash<QString, QString> tags;

    /// What was shown in its place, because it didn't come back in time
    MessagePtr copy;
};

/// Finds out which sent messages never appeared in chat.
///
/// Twitch answers every message with a USERSTATE if it was accepted or with a
/// NOTICE if it wasn't. An accepted message is also sent to everybody in chat,
/// including us, but in very fast chats that sometimes doesn't happen.
class SentMessages
{
public:
    using TimePoint = SentMessage::TimePoint;

    /// How long an accepted message may take to come back
    static constexpr std::chrono::milliseconds ECHO_TIME{1500};
    /// How long Twitch may take to answer
    static constexpr std::chrono::seconds ANSWER_TIME{10};
    /// For how long the copy is replaced if the message comes back after all
    static constexpr std::chrono::seconds LATE_TIME{60};

    struct Overdue {
        /// Accepted, but it didn't come back
        std::vector<SentMessage> notSeen;
        /// Twitch didn't answer at all
        std::vector<SentMessage> notAnswered;
    };

    void sent(const QString &channel, const QString &text, TimePoint now);
    void accepted(const QString &channel, QHash<QString, QString> tags,
                  TimePoint now);
    void refused(const QString &channel);

    /// The message came back.
    ///
    /// @returns What was shown in its place, if it took too long
    MessagePtr received(const QString &channel, const QString &id,
                        const QString &text);

    /// Takes out the messages that took too long
    Overdue takeOverdue(TimePoint now);

    /// Remembers what was shown instead of an overdue message
    void shown(SentMessage message, MessagePtr copy);

    /// True if `takeOverdue` has to be called again
    bool isWaiting() const;
    void clear();

private:
    std::vector<SentMessage> waiting_;
    std::vector<SentMessage> shown_;
};

}  // namespace chatterino::satorino

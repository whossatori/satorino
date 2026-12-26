// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Channel.hpp"
#include "controllers/highlights/HighlightCheck.hpp"
#include "controllers/highlights/MentionTabData.hpp"
#include "controllers/highlights/types/AnyHighlightForward.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QHash>
#include <QString>

#include <memory>
#include <vector>

namespace chatterino::satorino {

/// The channel behind a custom mentions tab. It's a mentions channel in every
/// way except for its name.
class MentionTabChannel final : public Channel
{
public:
    MentionTabChannel(const QString &id, QString title);

    const QString &getDisplayName() const override;
    const QString &getLocalizedName() const override;

    void setTitle(const QString &title);

private:
    QString title_;
};

/// Owns the channels of all custom mentions tabs.
class MentionTabs
{
public:
    MentionTabs();

    /// Returns null if this isn't the name of a custom tab. Tabs that were
    /// removed still get a channel, so that their splits don't turn into
    /// Twitch channels.
    ChannelPtr channel(const QString &channelName);

    std::vector<ChannelPtr> channels() const;

private:
    void rename();

    QHash<QString, std::shared_ptr<MentionTabChannel>> channels_;
    pajlada::Signals::SignalHolder connections_;
};

/// Wraps a check to include what matched in its result
HighlightCheck withMentionSources(HighlightCheck check,
                                  const highlights::AnyHighlight &highlight);

/// Where a message goes with the current settings
MentionRoute mentionRoute(const Message &message);

/// Adds a highlighted message to /mentions or the custom tabs. Does nothing if
/// it doesn't belong in any of them.
void publishMention(const MessagePtr &message);

/// Same as `publishMention` but for messages from the history
void publishMentionHistory(const std::vector<MessagePtr> &messages);

}  // namespace chatterino::satorino

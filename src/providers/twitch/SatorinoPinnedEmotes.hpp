// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/twitch/TwitchChannel.hpp"

#include <pajlada/signals/signal.hpp>
#include <QString>
#include <rapidjson/document.h>

namespace chatterino::satorino {

/// Builds the IRC "emotes" tag value for a pinned message from the fragments
/// in Twitch's GetPinnedChat response. Ranges count code points, like IRC.
/// Returns an empty string if there are no emotes or the fragments don't
/// add up to @a text.
QString pinnedEmotesTag(const rapidjson::Value &content, const QString &text);

/// Builds the message shown in the pinned banner with the channel's current
/// emotes. Returns null if the pin can't be parsed.
MessagePtrMut makePinnedMessage(const TwitchChannel::PinnedMessage &pin,
                                TwitchChannel *channel);

/// Fires in the GUI thread after a third-party emote set changed. The argument
/// is the Twitch room ID, or empty for a global set.
pajlada::Signals::Signal<QString> &emoteSetChanged();

/// Safe to call from any thread.
void notifyEmoteSetChanged(const QString &roomID = {});

}  // namespace chatterino::satorino

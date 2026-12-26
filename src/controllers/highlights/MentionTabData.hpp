// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>

namespace chatterino::satorino {

/// A phrase from a channel's own highlights
constexpr QStringView CHANNEL_PHRASE_SOURCE = u"channelphrase";

/// Set next to the highlight's own source if it's about the user and should
/// show in /mentions
constexpr QStringView USER_MENTION_SOURCE = u"@mention";

constexpr QStringView MENTION_TAB_PREFIX = u"/mentions-";

constexpr qsizetype MAX_MENTION_TABS = 32;

/// A split that collects messages that matched certain highlights
struct MentionTab {
    /// Short and lowercase, since it's part of the channel name
    QString id;
    QString name;
    /// Highlight types (e.g. "badge") or IDs of single highlights
    QStringList sources;

    bool operator==(const MentionTab &other) const = default;
};

struct MentionRoute {
    /// Add to /mentions
    bool mentions = false;
    /// Add to these tabs (IDs)
    QStringList tabs;

    bool operator==(const MentionRoute &other) const = default;
};

QString mentionTabId();
QString mentionTabChannelName(const QString &id);
/// The tab's ID, or empty if this isn't the channel of a custom tab
QString mentionTabIdFromChannel(const QString &channelName);

QVector<MentionTab> parseMentionTabs(const QString &json);
QString serializeMentionTabs(const QVector<MentionTab> &tabs);

/// Whether a highlight is about the user, i.e. their name or a reply to them
bool isUserMentionSource(QStringView id);

/// Decides where a highlighted message goes. Messages in a custom tab aren't
/// added to /mentions. Messages that mention the user stay in /mentions unless
/// a tab asks for user mentions.
///
/// @param showInMentions Whether /mentions would get it without custom tabs
/// @param onlyUserMentions Keep everything else out of /mentions
MentionRoute routeMention(const QStringList &sources, bool showInMentions,
                          const QVector<MentionTab> &tabs,
                          bool onlyUserMentions);

}  // namespace chatterino::satorino

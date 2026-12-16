// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QJsonArray>
#include <QRectF>
#include <QString>
#include <QStringView>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace chatterino::satorino {

// satorino: use logical coordinates after scrolling, including partial rows.
inline bool popupEmoteVisible(const QRectF &rect, const QRectF &viewport)
{
    return rect.intersects(viewport);
}

// satorino: one production order/classifier shared with the popup regression tests.
const std::array<QString, 2> &sevenTvPopupEmoteLabels();
std::size_t sevenTvPopupEmoteGroup(bool zeroWidth);

// satorino: display metadata only; no changes to emote parsing or availability.
enum class TwitchPopupEmoteCategory : std::size_t {
    Default,
    HypeTrain,
    Other,
};

TwitchPopupEmoteCategory twitchPopupEmoteCategory(QStringView type);
const std::array<QString, 3> &twitchPopupEmoteLabels();

enum class TwitchPopupEmoteFormat : std::size_t {
    Animated,
    Static,
    Unknown,
};

enum class TwitchPopupSubscriptionTier : std::size_t {
    Tier1,
    Tier2,
    Tier3,
    Unknown,
};

enum class TwitchPopupEmoteSection {
    Global,
    Subscriber,
    Bits,
};

TwitchPopupEmoteFormat twitchPopupEmoteFormat(const QJsonArray &formats);
TwitchPopupSubscriptionTier twitchPopupSubscriptionTier(QStringView type,
                                                          QStringView tier);
TwitchPopupEmoteSection twitchPopupEmoteSection(bool isSubLike, bool isBits);
enum class TwitchPopupFormatLayout {
    Mixed,
    SeparateSections,
    StaticOnTop,
    AnimatedOnTop,
};

constexpr std::optional<std::string_view> qmagicenumDisplayName(
    TwitchPopupFormatLayout layout) noexcept
{
    switch (layout)
    {
        case TwitchPopupFormatLayout::Mixed:
            return "Mixed";
        case TwitchPopupFormatLayout::SeparateSections:
            return "Separate sections";
        case TwitchPopupFormatLayout::StaticOnTop:
            return "Same section, static on top";
        case TwitchPopupFormatLayout::AnimatedOnTop:
            return "Same section, animated on top";
    }
    return {};
}

struct TwitchPopupSubscriberGrouping {
    bool splitByTier = true;
    TwitchPopupFormatLayout formatLayout = TwitchPopupFormatLayout::SeparateSections;
};

struct TwitchPopupSubscriberLabel {
    QString sectionTitle;
    QString rowTitle;
};

std::span<const TwitchPopupSubscriberLabel> twitchPopupSubscriberLabels(
    TwitchPopupSubscriberGrouping grouping = {});
std::size_t twitchPopupSubscriberGroup(
    TwitchPopupSubscriptionTier tier, TwitchPopupEmoteFormat format,
    TwitchPopupSubscriberGrouping grouping = {});

// satorino: popup-only stable partition; no widgets, sorting or source mutation.
template <typename T, typename Label = QString>
struct EmotePopupGroup {
    Label title;
    std::vector<T> emotes;
};

// The classifier returns an index into labels. Filtering happens before grouping,
// so empty subsections disappear without changing label or surviving-item order.
template <typename T, typename Labels, typename Classifier, typename Matcher>
auto groupEmotePopup(const std::vector<T> &emotes, const Labels &labels,
                     Classifier classify, Matcher matches)
{
    std::vector<std::vector<T>> buckets(labels.size());
    for (const auto &emote : emotes)
    {
        if (matches(emote))
        {
            buckets.at(static_cast<std::size_t>(classify(emote)))
                .push_back(emote);
        }
    }

    std::vector<EmotePopupGroup<T, typename Labels::value_type>> groups;
    for (std::size_t i = 0; i < labels.size(); ++i)
    {
        if (!buckets[i].empty())
        {
            groups.push_back({labels[i], std::move(buckets[i])});
        }
    }
    return groups;
}

template <typename T, typename MetadataFor, typename Matcher>
auto groupTwitchPopupSubscriberEmotes(const std::vector<T> &emotes,
                                      TwitchPopupSubscriberGrouping grouping,
                                      MetadataFor metadataFor, Matcher matches)
{
    bool hasKnownTier = false;
    auto groups = groupEmotePopup(
        emotes, twitchPopupSubscriberLabels(grouping),
        [&](const T &emote) {
            const auto [tier, format] = metadataFor(emote);
            hasKnownTier |= tier != TwitchPopupSubscriptionTier::Unknown;
            return twitchPopupSubscriberGroup(tier, format, grouping);
        },
        matches);

    // Only matched emotes contribute tier metadata. The unknown-tier rows
    // already have the same format labels and order as a block without tiers.
    if (grouping.splitByTier && !hasKnownTier)
    {
        for (auto &group : groups)
        {
            group.title.sectionTitle.clear();
        }
    }
    return groups;
}

}  // namespace chatterino::satorino

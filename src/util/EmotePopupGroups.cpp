// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "util/EmotePopupGroups.hpp"

namespace chatterino::satorino {

const std::array<QString, 2> &sevenTvPopupEmoteLabels()
{
    using namespace Qt::StringLiterals;
    static const std::array<QString, 2> labels{u"Zero-width emotes"_s,
                                               u"Emotes"_s};
    return labels;
}

std::size_t sevenTvPopupEmoteGroup(bool zeroWidth)
{
    return zeroWidth ? 0U : 1U;
}

// satorino: documented Get User Emotes types; unknown/restricted types stay other.
TwitchPopupEmoteCategory twitchPopupEmoteCategory(QStringView type)
{
    if (type == u"globals" || type == u"smilies")
    {
        return TwitchPopupEmoteCategory::Default;
    }
    if (type == u"hypetrain")
    {
        return TwitchPopupEmoteCategory::HypeTrain;
    }
    return TwitchPopupEmoteCategory::Other;
}

const std::array<QString, 3> &twitchPopupEmoteLabels()
{
    using namespace Qt::StringLiterals;
    // The API does not distinguish chest-only rewards from other Hype Train rewards.
    static const std::array<QString, 3> labels{
        u"Default emotes"_s, u"Hype Train emotes"_s, u"Other emotes"_s};
    return labels;
}

TwitchPopupEmoteFormat twitchPopupEmoteFormat(const QJsonArray &formats)
{
    bool hasStatic = false;
    for (const auto &format : formats)
    {
        if (format.toString() == u"animated")
        {
            return TwitchPopupEmoteFormat::Animated;
        }
        hasStatic |= format.toString() == u"static";
    }
    return hasStatic ? TwitchPopupEmoteFormat::Static
                     : TwitchPopupEmoteFormat::Unknown;
}

TwitchPopupSubscriptionTier twitchPopupSubscriptionTier(QStringView type,
                                                          QStringView tier)
{
    if (type == u"subscriptions")
    {
        if (tier == u"1000")
        {
            return TwitchPopupSubscriptionTier::Tier1;
        }
        if (tier == u"2000")
        {
            return TwitchPopupSubscriptionTier::Tier2;
        }
        if (tier == u"3000")
        {
            return TwitchPopupSubscriptionTier::Tier3;
        }
    }
    return TwitchPopupSubscriptionTier::Unknown;
}

TwitchPopupEmoteSection twitchPopupEmoteSection(bool isSubLike, bool isBits)
{
    if (isBits)
    {
        return TwitchPopupEmoteSection::Bits;
    }
    return isSubLike ? TwitchPopupEmoteSection::Subscriber
                     : TwitchPopupEmoteSection::Global;
}

std::span<const TwitchPopupSubscriberLabel> twitchPopupSubscriberLabels(
    TwitchPopupSubscriberGrouping grouping)
{
    using namespace Qt::StringLiterals;
    using Label = TwitchPopupSubscriberLabel;
    static const auto otherTitle = u"Other emotes"_s;
    static const std::array<Label, 12> separateByTier{{
        {{}, u"Tier 1 · Animated"_s},
        {{}, u"Tier 1 · Static"_s},
        {{}, u"Tier 1 · Other emotes"_s},
        {{}, u"Tier 2 · Animated"_s},
        {{}, u"Tier 2 · Static"_s},
        {{}, u"Tier 2 · Other emotes"_s},
        {{}, u"Tier 3 · Animated"_s},
        {{}, u"Tier 3 · Static"_s},
        {{}, u"Tier 3 · Other emotes"_s},
        {otherTitle, u"Animated"_s},
        {otherTitle, u"Static"_s},
        {otherTitle, otherTitle},
    }};
    static const std::array<Label, 3> separate{{
        {{}, u"Animated"_s},
        {{}, u"Static"_s},
        {{}, otherTitle},
    }};
    static const std::array<Label, 4> tiers{{
        {u"Tier 1"_s, {}},
        {u"Tier 2"_s, {}},
        {u"Tier 3"_s, {}},
        {otherTitle, {}},
    }};
    static const std::array<Label, 12> rowsByTier{
        tiers[0], tiers[0], tiers[0], tiers[1], tiers[1], tiers[1],
        tiers[2], tiers[2], tiers[2], tiers[3], tiers[3], tiers[3],
    };
    static const std::array<Label, 3> rows{};
    static const std::array<Label, 1> flat{};

    switch (grouping.formatLayout)
    {
        case TwitchPopupFormatLayout::Mixed:
            return grouping.splitByTier ? std::span<const Label>{tiers}
                                        : std::span<const Label>{flat};
        case TwitchPopupFormatLayout::SeparateSections:
            return grouping.splitByTier ? std::span<const Label>{separateByTier}
                                        : std::span<const Label>{separate};
        case TwitchPopupFormatLayout::StaticOnTop:
        case TwitchPopupFormatLayout::AnimatedOnTop:
            return grouping.splitByTier ? std::span<const Label>{rowsByTier}
                                        : std::span<const Label>{rows};
    }
    return {};
}

std::size_t twitchPopupSubscriberGroup(
    TwitchPopupSubscriptionTier tier, TwitchPopupEmoteFormat format,
    TwitchPopupSubscriberGrouping grouping)
{
    const auto tierIndex = grouping.splitByTier ? static_cast<std::size_t>(tier) : 0;
    if (grouping.formatLayout == TwitchPopupFormatLayout::Mixed)
    {
        return tierIndex;
    }

    if (grouping.formatLayout == TwitchPopupFormatLayout::StaticOnTop)
    {
        switch (format)
        {
            case TwitchPopupEmoteFormat::Animated:
                format = TwitchPopupEmoteFormat::Static;
                break;
            case TwitchPopupEmoteFormat::Static:
                format = TwitchPopupEmoteFormat::Animated;
                break;
            case TwitchPopupEmoteFormat::Unknown:
                break;
        }
    }
    constexpr auto formatCount =
        static_cast<std::size_t>(TwitchPopupEmoteFormat::Unknown) + 1;
    return tierIndex * formatCount + static_cast<std::size_t>(format);
}

}  // namespace chatterino::satorino

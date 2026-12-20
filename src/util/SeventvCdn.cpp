// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "util/SeventvCdn.hpp"

#include "common/QLogging.hpp"
#include "singletons/Settings.hpp"

#include <QStringView>
#include <QUrl>

namespace chatterino::seventv {

std::optional<CdnConfig> parseCdnConfig(const QString &value)
{
    if (value.size() > 2048)
    {
        return std::nullopt;
    }
    auto text = value.trimmed();
    if (text.isEmpty())
    {
        return CdnConfig{};
    }

    constexpr QStringView token = u"{url}";
    const auto pos = text.indexOf(token);
    auto probe = text;
    if (pos >= 0)
    {
        probe.replace(pos, token.size(), QStringLiteral("image"));
    }
    // Any remaining braces indicate an extra or unknown placeholder.
    const QUrl url(probe, QUrl::StrictMode);
    if (probe.contains(u'{') || probe.contains(u'}') || !url.isValid() ||
        url.scheme() != u"https" || url.host().isEmpty() ||
        url.authority().contains(u'@') || url.hasFragment())
    {
        return std::nullopt;
    }

    if (pos >= 0)
    {
        // The authority ends at the first slash or question mark after https://.
        const auto before = QStringView(text).left(pos).mid(8);
        if (!before.contains(u'/') && !before.contains(u'?'))
        {
            return std::nullopt;
        }
        return CdnConfig{text.left(pos), text.mid(pos + token.size())};
    }
    if (url.hasQuery())
    {
        return std::nullopt;
    }
    while (text.endsWith(u'/'))
    {
        text.chop(1);
    }
    return CdnConfig{text, std::nullopt};
}

QString resolveCdnUrl(const CdnConfig &config, const QString &source)
{
    constexpr QStringView origin = u"https://cdn.7tv.app";
    if (config.prefix.isEmpty() ||
        !source.startsWith(origin, Qt::CaseInsensitive))
    {
        return source;
    }

    const QUrl url(source, QUrl::StrictMode);
    if (!url.isValid() || url.host() != u"cdn.7tv.app" ||
        url.port(443) != 443 || url.authority().contains(u'@'))
    {
        return source;
    }

    if (config.suffix)
    {
        return config.prefix +
               QString::fromLatin1(QUrl::toPercentEncoding(source)) +
               *config.suffix;
    }

    // Preserve the original escaping, including encoded path separators.
    auto offset = origin.size();
    while (offset < source.size() && source[offset] != u'/' &&
           source[offset] != u'?' && source[offset] != u'#')
    {
        ++offset;
    }
    return config.prefix + source.mid(offset);
}

const CdnConfig &activeCdnConfig()
{
    static const auto config = [] {
        auto parsed =
            parseCdnConfig(getSettings()->satorinoSevenTVCDNUrl.getValue());
        if (!parsed)
        {
            qCWarning(chatterinoSeventv)
                << "Invalid 7TV CDN setting, using the original CDN.";
            return CdnConfig{};
        }
        return *parsed;
    }();
    return config;
}

}  // namespace chatterino::seventv

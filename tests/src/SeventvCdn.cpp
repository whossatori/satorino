// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "util/SeventvCdn.hpp"

#include "Test.hpp"

#include <QUrl>

using namespace chatterino::seventv;

TEST(SeventvCdn, DefaultUsesLilb)
{
    const auto config = parseCdnConfig(DEFAULT_CDN_URL);
    ASSERT_TRUE(config);
    EXPECT_EQ(resolveCdnUrl(*config, "https://cdn.7tv.app/paint/a.webp"),
              "https://cdn.lilb.dev/paint/a.webp");
}

TEST(SeventvCdn, ExplicitEmptyPreservesOriginal)
{
    const QString source = "https://cdn.7tv.app/emote/a/1x.webp";
    for (const auto *value : {"", "   "})
    {
        auto config = parseCdnConfig(value);
        ASSERT_TRUE(config);
        EXPECT_EQ(resolveCdnUrl(*config, source), source);
    }
}

TEST(SeventvCdn, MirrorPreservesPathAndQuery)
{
    for (const auto *base :
         {"https://mirror.example", "https://mirror.example/",
          " https://mirror.example/// "})
    {
        auto config = parseCdnConfig(base);
        ASSERT_TRUE(config);
        EXPECT_EQ(
            resolveCdnUrl(*config, "HTTPS://CDN.7TV.APP:443/a%2Fb?q=%20&x=1"),
            "https://mirror.example/a%2Fb?q=%20&x=1");
    }
    auto config = parseCdnConfig("https://example.com/images/7tv/");
    ASSERT_TRUE(config);
    for (const auto *path : {"/emote/id/4x.avif", "/badge/id/1x_static.webp",
                             "/paint/a.webp", "/user/id/avatar.webp", "/other"})
    {
        EXPECT_EQ(resolveCdnUrl(*config, QString("https://cdn.7tv.app") + path),
                  QString("https://example.com/images/7tv") + path);
    }
}

TEST(SeventvCdn, TemplateEncodesExactlyOneLayer)
{
    const QString source = "https://cdn.7tv.app/a%2Fb?q=1&x=2#frame";
    const QString nested =
        "https%3A%2F%2Fcdn.7tv.app%2Fa%252Fb%3Fq%3D1%26x%3D2%23frame";
    EXPECT_EQ(QUrl::fromPercentEncoding(nested.toLatin1()), source);
    auto query = parseCdnConfig("https://wsrv.nl/?n=-1&url={url}");
    ASSERT_TRUE(query);
    EXPECT_EQ(resolveCdnUrl(*query, source),
              "https://wsrv.nl/?n=-1&url=" + nested);
    auto path = parseCdnConfig("https://example.com/img/{url}?size=1");
    ASSERT_TRUE(path);
    EXPECT_EQ(resolveCdnUrl(*path, source),
              "https://example.com/img/" + nested + "?size=1");
}

TEST(SeventvCdn, OnlyExactHttpsOrigin)
{
    auto config = parseCdnConfig("https://mirror.example");
    ASSERT_TRUE(config);
    for (const QString source :
         {"https://cdn.7tv.app.example.com/a",
          "https://example.com/?url=cdn.7tv.app", "https://7tv.app/",
          "https://7tv.io/v3/users/twitch/1", "wss://events.7tv.io/v3",
          "https://api.cyex.tv/v1/cosmetics", "https://satorino.satos.cc/badge",
          "https://other.7tv.app/a", "https://cdn.7tv.app:444/a",
          "https://cdn.7tv.app@cdn.7tv.app/a", "https://user@cdn.7tv.app/a",
          "https://cdn.7tv.app@evil.example/a", "http://cdn.7tv.app/a",
          "//cdn.7tv.app/a", ":/satorino-paint.webp"})
    {
        EXPECT_EQ(resolveCdnUrl(*config, source), source);
    }
}

TEST(SeventvCdn, RejectInvalidEndpoints)
{
    for (const auto *value :
         {"mirror.example", "http://localhost", "ftp://example.com",
          "https:///path", "https://user:pw@example.com",
          "https://@example.com", "https://example.com/#",
          "https://example.com/{url}#fragment",
          "https://example.com/{url}?x={url}", "https://example.com/{path}",
          "https://example.com/{url}/{x}", "https://{url}.example.com",
          "https://example.com?x=1", "https://example.com?", "https://bad host",
          "https://example.com/%zz", "https://example.com:99999"})
    {
        EXPECT_FALSE(parseCdnConfig(value)) << value;
    }
    QString limit = "https://example.com/";
    limit += QString(2048 - limit.size(), u'a');
    EXPECT_TRUE(parseCdnConfig(limit));
    EXPECT_FALSE(parseCdnConfig(limit + u'a'));
}

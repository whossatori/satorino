// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <optional>

namespace chatterino::seventv {

// satorino: an explicitly stored empty string still selects the original.
inline constexpr auto DEFAULT_CDN_URL = "https://cdn.lilb.dev";

struct CdnConfig {
    QString prefix;
    // Present (possibly empty) only for templates.
    std::optional<QString> suffix;
};

std::optional<CdnConfig> parseCdnConfig(const QString &value);
QString resolveCdnUrl(const CdnConfig &config, const QString &source);

// Snapshot before the first download or settings edit, whichever comes first.
const CdnConfig &activeCdnConfig();

}  // namespace chatterino::seventv

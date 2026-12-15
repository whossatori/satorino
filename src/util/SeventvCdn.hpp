// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <optional>

namespace chatterino::seventv {

struct CdnConfig {
    QString prefix;
    // Present (possibly empty) only for templates.
    std::optional<QString> suffix;
};

std::optional<CdnConfig> parseCdnConfig(const QString &value);
QString resolveCdnUrl(const CdnConfig &config, const QString &source);

}  // namespace chatterino::seventv

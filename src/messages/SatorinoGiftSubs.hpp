// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace chatterino {

struct Message;
class MessageSink;

namespace satorino {

enum class GiftSubsDisplay : uint8_t {
    Individual,
    SummaryOnly,
    SummaryWithRecipients,
};

constexpr std::optional<std::string_view> qmagicenumDisplayName(
    GiftSubsDisplay mode) noexcept
{
    switch (mode)
    {
        case GiftSubsDisplay::Individual:
            return "Individual gift messages";
        case GiftSubsDisplay::SummaryOnly:
            return "Summary only";
        case GiftSubsDisplay::SummaryWithRecipients:
            return "Summary + recipient list";
    }
    return {};
}

// One tracker per message sink, so live chat and a history replay are independent.
class CommunityGiftBatches
{
public:
    void addSummary(const QString &id, GiftSubsDisplay mode,
                    const QString &alternate = {}, int anonymousCount = 0,
                    const QDateTime &time = {});
    bool addRecipient(const QString &batchId, const QString &recipientId,
                      const QString &name, const QDateTime &time,
                      MessageSink &sink, bool anonymous = false,
                      const QString &alternate = {});

private:
    struct Batch {
        QString id;
        GiftSubsDisplay mode;
        QString alternate;
        int remaining;
        QDateTime summaryTime;
        QSet<QString> recipientIds{};
        QStringList names{};
        QDateTime firstRecipientTime{};
        std::weak_ptr<const Message> message{};
    };

    std::vector<Batch> batches_;
};

}  // namespace satorino
}  // namespace chatterino

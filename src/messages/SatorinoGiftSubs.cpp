// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "messages/SatorinoGiftSubs.hpp"

#include "controllers/highlights/types/AnyHighlight.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageSink.hpp"
#include "singletons/Settings.hpp"

#include <algorithm>
#include <cstddef>

namespace {

constexpr std::size_t MAX_BATCHES = 16;
constexpr qsizetype MAX_RECIPIENTS = 1000;

}  // namespace

namespace chatterino::satorino {

void CommunityGiftBatches::addSummary(const QString &id, GiftSubsDisplay mode,
                                      const QString &alternate, int anonymousCount,
                                      const QDateTime &time)
{
    if (mode == GiftSubsDisplay::Individual ||
        (id.isEmpty() && anonymousCount <= 0) ||
        (!id.isEmpty() && std::ranges::find(this->batches_, id, &Batch::id) !=
                              this->batches_.end()))
    {
        return;
    }

    if (this->batches_.size() == MAX_BATCHES)
    {
        this->batches_.erase(this->batches_.begin());
    }
    this->batches_.push_back({.id = id,
                              .mode = mode,
                              .alternate = alternate,
                              .remaining = std::min(anonymousCount, int(MAX_RECIPIENTS)),
                              .summaryTime = time});
}

bool CommunityGiftBatches::addRecipient(const QString &batchId,
                                        const QString &recipientId,
                                        const QString &name,
                                        const QDateTime &time,
                                        MessageSink &sink, bool anonymous,
                                        const QString &alternate)
{
    auto batch = this->batches_.end();
    if (!batchId.isEmpty())
    {
        batch = std::ranges::find(this->batches_, batchId, &Batch::id);
    }
    // satorino: only use secondary IDs for anonymous notices. Without a
    // common ID, require one unambiguous, recent, counted anonymous batch.
    if (anonymous && batch == this->batches_.end())
    {
        batch = std::ranges::find_if(this->batches_, [&](const Batch &candidate) {
            return candidate.summaryTime.isValid() &&
                   ((!candidate.alternate.isEmpty() && candidate.alternate == batchId) ||
                    (!alternate.isEmpty() &&
                     (alternate == candidate.id || alternate == candidate.alternate)));
        });
    }
    if (anonymous && batch == this->batches_.end() && time.isValid())
    {
        for (auto it = this->batches_.begin(); it != this->batches_.end(); ++it)
        {
            if (!it->summaryTime.isValid() || it->remaining <= 0 ||
                (!batchId.isEmpty() && !it->id.isEmpty()))
            {
                continue;
            }
            const auto age = it->summaryTime.msecsTo(time);
            if (age >= 0 && age <= 10000)
            {
                if (batch != this->batches_.end())
                {
                    return false;
                }
                batch = it;
            }
        }
    }
    if (batch == this->batches_.end())
    {
        return false;
    }
    if (batch->remaining > 0 && !batch->recipientIds.contains(recipientId))
    {
        --batch->remaining;
        if (batch->mode == GiftSubsDisplay::SummaryOnly)
        {
            batch->recipientIds.insert(recipientId);
        }
    }
    if (batch->mode == GiftSubsDisplay::SummaryOnly)
    {
        return true;
    }
    if (name.isEmpty() || batch->names.size() >= MAX_RECIPIENTS)
    {
        return false;
    }
    if (batch->recipientIds.contains(recipientId))
    {
        return true;
    }

    if (batch->names.isEmpty())
    {
        batch->firstRecipientTime = time;
    }
    batch->recipientIds.insert(recipientId);
    batch->names.push_back(name);

    MessageBuilder builder(systemMessage,
                           "Users gifted: " + batch->names.join(", "),
                           batch->firstRecipientTime.time());
    builder->timestamp = batch->firstRecipientTime;
    builder->flags.set(MessageFlag::Subscription, MessageFlag::DoNotLog);
    // satorino: borrow only the subscription tint. The original notice
    // already handled sounds, mentions and window alerts.
    const auto rules = getSettings()->sharedHighlights.readOnly();
    for (const auto &rule : *rules)
    {
        const auto *sub = std::get_if<highlights::SubscriptionsHighlight>(&rule);
        if (sub && highlights::isEnabled(rule))
        {
            const auto color = sub->outcome.getBackgroundColor();
            if (color && color->isValid())
            {
                builder->flags.set(MessageFlag::Highlighted);
                builder->highlightColor = color;
                break;
            }
        }
    }
    auto updated = builder.release();
    const auto previous = batch->message.lock();
    batch->message = updated;
    if (previous)
    {
        sink.replaceMessage(previous, updated);
    }
    else
    {
        sink.addMessage(updated, MessageContext::Original);
    }
    return true;
}

}  // namespace chatterino::satorino

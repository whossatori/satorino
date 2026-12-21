// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Common.hpp"
#include "common/FlagsEnum.hpp"
#include "messages/layouts/MessageLayoutContainer.hpp"

#include <QColor>  // satorino: local flag background
#include <QPixmap>
#include <QRegion>

#include <cinttypes>
#include <memory>
#include <optional>
#include <vector>

namespace chatterino {

struct Message;
class MessageElement;  // satorino: layout-owned local flag prefix
using MessagePtr = std::shared_ptr<const Message>;

struct Selection;
struct MessageLayoutContainer;
class MessageLayoutElement;
struct MessagePaintContext;
struct MessageLayoutContext;

enum class MessageElementFlag : int64_t;
using MessageElementFlags = FlagsEnum<MessageElementFlag>;

enum class MessageLayoutFlag : uint8_t {
    /// The message is the selected review in the /automod queue
    AutoModReviewSelected = 1 << 0,
    RequiresBufferUpdate = 1 << 1,
    RequiresLayout = 1 << 2,
    AlternateBackground = 1 << 3,
    Collapsed = 1 << 4,
    Expanded = 1 << 5,
    IgnoreHighlights = 1 << 6,
    /// The message is laid out in the /automod queue
    AutoModReviewChannel = 1 << 7,
};
using MessageLayoutFlags = FlagsEnum<MessageLayoutFlag>;

struct MessagePaintResult {
    QRegion animatedRegion;
};

class MessageLayout
{
public:
    MessageLayout(MessagePtr message_);
    ~MessageLayout();

    MessageLayout(const MessageLayout &) = delete;
    MessageLayout &operator=(const MessageLayout &) = delete;

    MessageLayout(MessageLayout &&) = delete;
    MessageLayout &operator=(MessageLayout &&) = delete;

    const Message *getMessage();
    const MessagePtr &getMessagePtr() const;

    int getHeight() const;
    int getFirstLineHeight() const;
    int getWidth() const;
    int getLayoutContentWidth() const;
    size_t getLineCount() const;

    MessageLayoutFlags flags;

    bool layout(const MessageLayoutContext &ctx, bool shouldInvalidateBuffer);
    /// Updates the cached size of the message without keeping its layout
    /// elements around if they were freed
    bool layoutForMeasurement(const MessageLayoutContext &ctx);

    MessagePaintResult paint(const MessagePaintContext &ctx);
    void invalidateBuffer();
    void deleteBuffer();
    /// Frees the drawing buffer and the layout elements. The cached size is
    /// kept, the elements are recreated by the next call to layout().
    void deleteCache();
    bool hasCache() const;

    const MessageLayoutElement *getElementAt(QPointF point) const;

    std::pair<int, int> getWordBounds(
        const MessageLayoutElement *hoveredElement, QPointF relativePos) const;

    size_t getLastCharacterIndex() const;

    size_t getFirstMessageCharacterIndex() const;

    size_t getSelectionIndex(QPointF position) const;
    void addSelectionText(QString &str, uint32_t from = 0,
                          uint32_t to = UINT32_MAX,
                          CopyMode copymode = CopyMode::Everything);

    bool isDisabled() const;

private:
    bool layoutImpl(const MessageLayoutContext &ctx,
                    bool shouldInvalidateBuffer, bool retainContainer);
    bool updateSatorinoBadges();
    void actuallyLayout(const MessageLayoutContext &ctx);
    void updateBuffer(QPixmap *buffer, const MessagePaintContext &ctx);

    QPixmap *ensureBuffer(QPainter &painter, qreal width, bool clear);

    const MessagePtr message_;
    // satorino: declared before container so the prefix outlives its layout elements.
    std::unique_ptr<MessageElement> localFlagMark_;
    std::unique_ptr<MessageElement> lateSevenTV_;  // satorino: late grant
    // Null uses the original message. An empty replacement hides old badges.
    using LiveBadges = std::vector<std::unique_ptr<MessageElement>>;
    std::unique_ptr<LiveBadges> satorinoBadges_;
    unsigned satorinoRevision_ = 0;
    std::unique_ptr<MessageLayoutContainer> container_;
    // satorino: layout owns the late element just like the local prefix.
    unsigned sevenTVRevision_ = 0;
    std::shared_ptr<const cyextv::Pending> pendingBadge_;
    std::optional<QColor> localFlagBackground_;
    std::optional<QColor>
        nativeFlagBackground_;  // satorino: higher than ordinary/local highlights
    std::unique_ptr<QPixmap> buffer_;
    bool bufferValid_ = false;

    // cached from the container so they stay valid after deleteCache()
    qreal height_ = 0;
    int firstLineHeight_ = 0;
    int width_ = 0;
    int layoutContentWidth_ = 0;
    size_t lineCount_ = 0;
    size_t firstMessageCharacterIndex_ = 0;
    size_t lastCharacterIndex_ = 0;
    int currentLayoutWidth_ = -1;
    int layoutState_ = -1;
    std::uint32_t themeGeneration_ = 0;
    float scale_ = -1;
    float imageScale_ = -1.F;
    float emoteScale_ = -1.F;
    float badgeScale_ = -1.F;
    bool centerBadges_ = false;
    MessageElementFlags currentWordFlags_;

#ifdef FOURTF

    unsigned int layoutCount_ = 0;
    unsigned int bufferUpdatedCount_ = 0;
#endif
};

using MessageLayoutPtr = std::shared_ptr<MessageLayout>;

}  // namespace chatterino

// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QRectF>
#include <QString>

class QIcon;
class QPainter;
namespace chatterino::satorino {
QString redeemChannelKey(const QString &primaryId, const QString &fallbackId);
bool redeemPinVisible(bool enabled, bool storedPinned);
QString redeemPinTooltip(bool pinned, bool channelReady, bool rewardReady,
                         bool failed = false);
QRectF redeemStarRect(const QRectF &image);
// Auto redeem button next to the pin.
struct AutoRedeemButtonState {
    bool on = false;
    bool channelReady = false;
    bool supported = false;
    /// The reward's current cooldown is known
    bool fresh = false;
    /// Redeemed once because there's no cooldown
    bool once = false;
};
bool autoRedeemButtonEnabled(const AutoRedeemButtonState &state);
QString autoRedeemTooltip(const AutoRedeemButtonState &state);
QIcon autoRedeemIcon(bool on, int size, qreal dpr);
void paintRedeemStar(QPainter &painter, const QRectF &image);
}  // namespace chatterino::satorino

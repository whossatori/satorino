// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QPixmap>
#include <QWidget>

namespace chatterino {

/// The channel's profile banner behind the header of a usercard. It spans from
/// the top of `parent` to `bottomEdge` and fades out towards it. Not part of a
/// layout, so the usercard keeps its size with or without a banner.
class SatorinoUsercardBanner : public QWidget
{
public:
    /// `bottomEdge` must be a descendant of `parent`.
    SatorinoUsercardBanner(QWidget *parent, QWidget *bottomEdge);

    /// Shows `image`; a null image hides the banner.
    void setImage(const QPixmap &image);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void updatePosition();
    QPixmap render() const;

    QWidget *bottomEdge_;
    QPixmap image_;
    // Animated avatars repaint the area behind them, so keep the result.
    QPixmap rendered_;
};

}  // namespace chatterino

// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/SatorinoUsercardBanner.hpp"

#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPaintEvent>

namespace chatterino {

namespace {

// Dimmed towards the window colour, so the text on top stays readable.
constexpr qreal BANNER_OPACITY = 0.5;
// The part of the height that stays at full strength before fading out.
constexpr qreal BANNER_FADE_START = 0.45;

}  // namespace

SatorinoUsercardBanner::SatorinoUsercardBanner(QWidget *parent,
                                               QWidget *bottomEdge)
    : QWidget(parent)
    , bottomEdge_(bottomEdge)
{
    // Clicks and dragging reach the usercard as if this wasn't here.
    this->setAttribute(Qt::WA_TransparentForMouseEvents);
    this->hide();
    this->lower();
    parent->installEventFilter(this);
    bottomEdge->installEventFilter(this);
}

void SatorinoUsercardBanner::setImage(const QPixmap &image)
{
    this->image_ = image;
    this->rendered_ = {};
    this->updatePosition();
    this->setVisible(!image.isNull());
    this->update();
}

bool SatorinoUsercardBanner::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::Move)
    {
        this->updatePosition();
    }
    return QWidget::eventFilter(watched, event);
}

void SatorinoUsercardBanner::updatePosition()
{
    auto *parent = this->parentWidget();
    const auto bottom = this->bottomEdge_->mapTo(parent, QPoint{}).y();
    this->setGeometry(0, 0, parent->width(), bottom);
}

QPixmap SatorinoUsercardBanner::render() const
{
    const qreal dpr = this->devicePixelRatioF();
    QPixmap result((QSizeF(this->size()) * dpr).toSize());
    result.setDevicePixelRatio(dpr);
    result.fill(Qt::transparent);

    // Cover the whole area and crop the overflow evenly.
    const QRectF target = this->rect();
    const auto visible =
        target.size().scaled(QSizeF(this->image_.size()), Qt::KeepAspectRatio);
    const QRectF source((this->image_.width() - visible.width()) / 2,
                        (this->image_.height() - visible.height()) / 2,
                        visible.width(), visible.height());

    QPainter painter(&result);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(target, this->image_, source);

    // Keep only as much of the image as the gradient is opaque.
    QLinearGradient fade(target.topLeft(), target.bottomLeft());
    fade.setColorAt(0, QColor::fromRgbF(0, 0, 0, BANNER_OPACITY));
    fade.setColorAt(BANNER_FADE_START,
                    QColor::fromRgbF(0, 0, 0, BANNER_OPACITY));
    fade.setColorAt(1, Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    painter.fillRect(target, fade);
    return result;
}

void SatorinoUsercardBanner::paintEvent(QPaintEvent * /*event*/)
{
    if (this->image_.isNull() || this->size().isEmpty())
    {
        return;
    }
    const auto expected =
        (QSizeF(this->size()) * this->devicePixelRatioF()).toSize();
    if (this->rendered_.size() != expected)
    {
        this->rendered_ = this->render();
    }
    QPainter painter(this);
    painter.drawPixmap(0, 0, this->rendered_);
}

}  // namespace chatterino

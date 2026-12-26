// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/Label.hpp"

#include <boost/signals2/connection.hpp>
#include <QColor>
#include <QFutureWatcher>
#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class QPainter;

namespace chatterino {

class Paint;

struct TitlePaintFrame {
    QImage image;
    int delay = 0;
};

struct TitlePaintAnimation {
    std::vector<TitlePaintFrame> frames;
    // QImageReader repetitions after the first play; -1 means forever.
    int loops = 0;
};

// Uses only the embedded resource and Qt's webp handler; safe on a worker.
TitlePaintAnimation loadSatorinoTitlePaint();

class SatorinoTitleLabel : public Label
{
public:
    SatorinoTitleLabel();
    void setPaintEnabled(bool enabled);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void updateSize() override;

private:
    QFont titleFont() const;
    void loadIfNeeded();
    bool canAnimate() const;
    void syncTimer();
    void pauseTimer();
    void advanceFrame();

    // 7TV paint in place of the default animation: the account's own paint if
    // that's enabled, then the custom ID, otherwise none.
    void resetOwnPaint();
    void requestOwnPaint();
    void readFeedPaint();
    void refreshPaint();
    bool drawPaint(QPainter &painter, const QRectF &bounds, const QFont &font);

    QPointer<QWidget> observedWindow_;
    QFutureWatcher<TitlePaintAnimation> loader_;
    TitlePaintAnimation animation_;
    QTimer timer_;
    std::size_t frame_ = 0;
    int remainingLoops_ = 0;
    int remainingDelay_ = -1;
    bool enabled_ = true;
    bool loadRequested_ = false;
    bool finished_ = false;

    std::shared_ptr<Paint> paint_;
    // Last good rendering, for when 7TV's image was unloaded in the meantime.
    QPixmap paintPixmap_;
    bool paintShown_ = false;
    QString ownPaintId_;
    QString feedPaintId_;
    QString requestedPaintId_;
    std::uint64_t ownPaintGeneration_ = 0;
    QTimer paintRefreshTimer_;
    boost::signals2::scoped_connection accountConnection_;
};

}  // namespace chatterino

// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Emote.hpp"

#include "messages/Image.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"
#include "mocks/BaseApplication.hpp"
#include "Test.hpp"

#include <QPainter>

using namespace chatterino;

TEST(CyexTvBadges, ChatRowPreservesSourceEdgesWhenDownsampling)
{
    mock::BaseApplication app;
    for (const auto background : {Qt::transparent, Qt::red})
    {
        // A narrow transparent margin at each corner, or an opaque square.
        QPixmap source(128, 128);
        source.fill(background);
        {
            QPainter painter(&source);
            painter.fillRect(3, 0, 122, 128, Qt::green);
            painter.fillRect(0, 3, 128, 122, Qt::green);
        }
        const auto image = Image::fromResourcePixmap(source, 18.0 / 128);
        BadgeElement badge(std::make_shared<Emote>(),
                           MessageElementFlag::BadgeCyexTv);
        for (const auto dpr : {1.0, 1.5})
        {
            for (const auto scale : {1.0, 1.25, 1.5, 2.0, 5.0})
            {
                const auto size = image->size() * scale;
                ImageLayoutElement element(badge, image, size);
                QImage row((size * dpr).toSize(),
                           QImage::Format_ARGB32_Premultiplied);
                row.setDevicePixelRatio(dpr);
                row.fill(Qt::transparent);
                QPainter painter(&row);
                painter.setRenderHint(QPainter::Antialiasing,
                                      background == Qt::red);
                const auto hints = painter.renderHints();
                MessageLayoutElement &layout = element;
                layout.paint(painter, {});
                EXPECT_EQ(painter.renderHints(), hints);
                painter.end();

                const auto bounds = row.rect();
                for (const auto corner :
                     {bounds.topLeft(), bounds.topRight(), bounds.bottomLeft(),
                      bounds.bottomRight()})
                {
                    EXPECT_EQ(row.pixelColor(corner), QColor(background))
                        << "scale " << scale << ", DPR " << dpr;
                }
                EXPECT_EQ(row.pixelColor(bounds.center()), QColor(Qt::green));
            }
        }
    }
}

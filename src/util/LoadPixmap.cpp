// SPDX-FileCopyrightText: 2024 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/LoadPixmap.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "util/SeventvCdn.hpp"

#include <QBuffer>
#include <QImageReader>
#include <QLoggingCategory>
#include <QPixmap>

#include <utility>

namespace chatterino {

void loadPixmapFromUrl(const Url &url, std::function<void(QPixmap)> &&callback)
{
    const auto download =
        seventv::resolveCdnUrl(seventv::activeCdnConfig(), url.string);
    auto request = NetworkRequest(download).concurrent();
    if (download != url.string)
    {
        request = std::move(request).redactUrl();
    }
    std::move(request)
        .cache()
        .onSuccess(
            [callback = std::move(callback), url](const NetworkResult &result) {
                auto data = result.getData();
                QBuffer buffer(&data);
                buffer.open(QIODevice::ReadOnly);
                QImageReader reader(&buffer);

                if (!reader.canRead() || reader.size().isEmpty())
                {
                    qCWarning(chatterinoImage)
                        << "Can't read image file at" << url.string << ":"
                        << reader.errorString();
                    return;
                }

                QImage image = reader.read();
                if (image.isNull())
                {
                    qCWarning(chatterinoImage)
                        << "Failed reading image at" << url.string << ":"
                        << reader.errorString();
                    return;
                }

                callback(QPixmap::fromImage(image));
            })
        .execute();
}

}  // namespace chatterino

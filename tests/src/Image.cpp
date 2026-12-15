// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Image.hpp"

#include "controllers/emotes/EmoteController.hpp"
#include "messages/Emote.hpp"
#include "mocks/BaseApplication.hpp"
#include "providers/seventv/SeventvEmotes.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"

#include <pajlada/signals/scoped-connection.hpp>
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

using namespace chatterino;

namespace {

class ImageApplication : public mock::BaseApplication
{
public:
    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    EmoteController emotes;
};

class ImageWindowApplication : public ImageApplication
{
public:
    WindowManager *getWindows() override
    {
        return &this->windows_;
    }

private:
    WindowManager windows_{this->args, this->paths_, this->settings,
                           this->theme, this->fonts};
};

bool waitForImageState(auto predicate)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < 3000)
    {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    return predicate();
}

QPixmap makePixmap(QSize size, Qt::GlobalColor color)
{
    QPixmap pixmap(size);
    pixmap.fill(color);
    return pixmap;
}

bool hasColor(const detail::Frames &frames, QColor color)
{
    const auto pixmap = frames.current();
    return pixmap && pixmap->toImage().pixelColor(0, 0) == color;
}

}  // namespace

TEST(Image, EmptyCachedFrames)
{
    ImageApplication app;
    detail::Frames frames;
    EXPECT_TRUE(frames.empty());
    EXPECT_FALSE(frames.animated());
    EXPECT_FALSE(frames.current());
    EXPECT_FALSE(frames.frameSize());
}

TEST(Image, StaticCachedFrame)
{
    ImageApplication app;
    detail::Frames frames(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
    });
    EXPECT_FALSE(frames.empty());
    EXPECT_FALSE(frames.animated());

    EXPECT_TRUE(hasColor(frames, Qt::red));
}

TEST(Image, CachedFramesCatchUpToSharedTimer)
{
    ImageWindowApplication app;
    detail::Frames frames(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
        {.image = makePixmap({2, 2}, Qt::blue), .duration = 60},
    });
    ASSERT_TRUE(frames.animated());
    ASSERT_EQ(frames.frameSize(), QSize(1, 1));

    auto *timer = app.emotes.getGIFTimer();
    pajlada::Signals::ScopedConnection repaintConnection;
    repaintConnection = app.getWindows()->gifRepaintRequested.connect([&] {
        const auto tick = timer->position() / GIF_FRAME_LENGTH;
        if (tick == 1 || tick == 9)
        {
            EXPECT_TRUE(hasColor(frames, Qt::red));
        }
        else if (tick == 2 || tick == 8)
        {
            EXPECT_TRUE(hasColor(frames, Qt::blue));
        }
    });
    // Skip six ticks between frame reads, including a full animation cycle.
    timer->initialize();
    ASSERT_TRUE(waitForImageState([&] {
        return timer->position() >= 9 * GIF_FRAME_LENGTH;
    }));
    EXPECT_EQ(frames.frameSize(), QSize(1, 1));
}

TEST(Image, ClearAnimatedCachedFrames)
{
    ImageApplication app;
    detail::Frames frames(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
        {.image = makePixmap({1, 1}, Qt::blue), .duration = 60},
    });
    frames.clear();
    EXPECT_TRUE(frames.empty());
    EXPECT_FALSE(frames.animated());
    EXPECT_FALSE(frames.current());
    EXPECT_FALSE(frames.frameSize());
}

TEST(Image, ManualRetryRecoversFailedDownload)
{
    ImageWindowApplication app;
    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("badge.png"));
    const auto image =
        Image::fromUrl(Url{QUrl::fromLocalFile(file).toString()});

    image->load();
    ASSERT_TRUE(waitForImageState([&] {
        return image->isEmpty();
    }));

    ASSERT_TRUE(makePixmap({1, 1}, Qt::green).save(file, "PNG"));
    image->retryIfFailed();
    const bool loaded = waitForImageState([&] {
        return image->loaded();
    });
    QCoreApplication::processEvents();

    ASSERT_TRUE(loaded);
    EXPECT_FALSE(image->isEmpty());
    const auto pixmap = image->pixmapOrLoad();
    ASSERT_TRUE(pixmap);
    EXPECT_EQ(pixmap->toImage().pixelColor(0, 0), Qt::green);
}

TEST(Image, SevenTVManualRefreshKeepsLiveSetAndRearmsFailedImages)
{
    ImageWindowApplication app;
    EmoteMap current;
    EXPECT_FALSE(SeventvEmotes::prepareChannelRefresh(current));

    QTemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("emote.png"));
    auto failed = Image::fromUrl(Url{QUrl::fromLocalFile(file).toString()});
    failed->load();
    ASSERT_TRUE(waitForImageState([&] {
        return failed->isEmpty();
    }));

    auto emote = std::make_shared<Emote>();
    emote->images = ImageSet(failed);
    current.emplace(EmoteName{QStringLiteral("example")}, emote);
    EXPECT_TRUE(SeventvEmotes::prepareChannelRefresh(current));
    EXPECT_FALSE(failed->isEmpty());
    EXPECT_FALSE(failed->loaded());
    EXPECT_TRUE(emote->images.getImage2()->isEmpty());

    ASSERT_TRUE(makePixmap({1, 1}, Qt::green).save(file, "PNG"));
    failed->load();
    ASSERT_TRUE(waitForImageState([&] {
        return failed->loaded();
    }));
    EXPECT_TRUE(SeventvEmotes::prepareChannelRefresh(current));
    EXPECT_TRUE(failed->loaded());
}

TEST(Image, BudgetKeepsImagesWithinLimit)
{
    const auto now = std::chrono::steady_clock::now();
    const std::vector<detail::ImageBudgetEntry> entries{
        {.bytes = 50, .lastUsed = now, .evictable = true},
        {.bytes = 50, .lastUsed = now, .evictable = true},
    };

    EXPECT_TRUE(detail::pickImageBudgetEvictions(entries, 100, 50).empty());
}

TEST(Image, BudgetEvictsLeastRecentlyUsedFirst)
{
    using std::chrono::seconds;
    const auto now = std::chrono::steady_clock::now();
    const std::vector<detail::ImageBudgetEntry> entries{
        {.bytes = 40, .lastUsed = now - seconds(10), .evictable = true},
        {.bytes = 40, .lastUsed = now - seconds(30), .evictable = true},
        {.bytes = 40, .lastUsed = now - seconds(60), .evictable = false},
        {.bytes = 40, .lastUsed = now - seconds(20), .evictable = true},
    };

    // 160 bytes are over the limit, the two oldest evictable entries bring
    // it down to the target
    EXPECT_EQ(detail::pickImageBudgetEvictions(entries, 100, 80),
              (std::vector<size_t>{1, 3}));
}

TEST(Image, BudgetOnlyEvictsEvictableImages)
{
    using std::chrono::seconds;
    const auto now = std::chrono::steady_clock::now();
    const std::vector<detail::ImageBudgetEntry> entries{
        {.bytes = 100, .lastUsed = now - seconds(60), .evictable = false},
        {.bytes = 40, .lastUsed = now - seconds(10), .evictable = true},
        {.bytes = 100, .lastUsed = now - seconds(30), .evictable = false},
    };

    // the target can't be reached, everything that may go is evicted
    EXPECT_EQ(detail::pickImageBudgetEvictions(entries, 200, 100),
              (std::vector<size_t>{1}));

    const std::vector<detail::ImageBudgetEntry> pinned{
        {.bytes = 300, .lastUsed = now - seconds(60), .evictable = false},
    };
    EXPECT_TRUE(detail::pickImageBudgetEvictions(pinned, 200, 100).empty());
}

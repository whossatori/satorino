// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/SatorinoTitleLabel.hpp"

#include "providers/seventv/SeventvPaints.hpp"
#include "Test.hpp"

using namespace chatterino;

TEST(SatorinoTitlePaint, EmbeddedWebpDecodesItsAnimationAndAuthoredDelays)
{
    const auto animation = loadSatorinoTitlePaint();
    ASSERT_EQ(animation.frames.size(), 150);
    EXPECT_EQ(animation.loops, -1);
    for (const auto &frame : animation.frames)
    {
        EXPECT_EQ(frame.image.size(), QSize(260, 64));
        EXPECT_EQ(frame.delay, 50);
    }
}

TEST(SatorinoTitlePaint, PaintIdsAreReadFromIdsAndLinks)
{
    const QString id = "01JHXJFACX42RV996VE9933TB8";
    EXPECT_EQ(SeventvPaints::normalizePaintID(id), id);
    EXPECT_EQ(SeventvPaints::normalizePaintID("  " + id.toLower() + "\n"), id);
    EXPECT_EQ(
        SeventvPaints::normalizePaintID("https://7tv.app/paints/" + id + "?a"),
        id);
}

TEST(SatorinoTitlePaint, OtherTextIsNotAPaintId)
{
    for (const QString text : {
             "",
             "Emerald Doppler",
             "01JHXJFACX42RV996VE9933TB",    // too short
             "01JHXJFACX42RV996VE9933TB80",  // too long
             "91JHXJFACX42RV996VE9933TB8",   // out of range
             "01JHXJFACX42RV996VE9933TBU",   // not in the alphabet
         })
    {
        EXPECT_EQ(SeventvPaints::normalizePaintID(text), "") << text;
    }
}

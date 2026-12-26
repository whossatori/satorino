// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/layout/SatorinoWrapRow.hpp"

#include "Test.hpp"

#include <QWidget>

using namespace chatterino;

TEST(SatorinoWrapRow, SplitsOnlyWhenTheNextItemDoesNotFit)
{
    using Counts = std::vector<int>;
    EXPECT_EQ(SatorinoWrapRow::split({}, 5, 100), Counts{});
    EXPECT_EQ(SatorinoWrapRow::split({40, 40, 10}, 5, 100), (Counts{3}));
    EXPECT_EQ(SatorinoWrapRow::split({40, 40, 11}, 5, 100), (Counts{2, 1}));
    EXPECT_EQ(SatorinoWrapRow::split({200, 10}, 5, 100), (Counts{1, 1}));
}

TEST(SatorinoWrapRow, MinimumSizeFollowsTheWidthAndSkipsHiddenWidgets)
{
    QWidget parent;
    auto *row = new SatorinoWrapRow(&parent);
    row->setContentsMargins(0, 0, 0, 0);
    std::vector<QWidget *> children;
    for (int i = 0; i < 3; i++)
    {
        auto *child = new QWidget;
        child->setFixedSize(50, 20);
        row->addWidget(child);
        children.push_back(child);
    }

    row->setGeometry({0, 0, 400, 20});
    EXPECT_EQ(row->minimumSize(), QSize(50, 20));
    EXPECT_EQ(children[2]->y(), 0);

    row->setGeometry({0, 0, 60, 100});
    EXPECT_EQ(row->minimumSize(), QSize(50, 68));
    EXPECT_EQ(children[0]->x(), 5);
    EXPECT_EQ(children[2]->y(), 48);

    children[1]->hide();
    EXPECT_EQ(row->minimumSize(), QSize(50, 44));
}

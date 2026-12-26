// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QLayout>

#include <vector>

namespace chatterino {

/// A centred row of widgets that continues on the next line if there's not
/// enough width.
///
/// Unlike FlowLayout, hidden widgets don't take up space, and the minimum
/// height includes all lines at the current width. Windows ignore
/// height-for-width in their minimum size, so they'd cut off the last line.
class SatorinoWrapRow : public QLayout
{
public:
    explicit SatorinoWrapRow(QWidget *parent = nullptr);
    ~SatorinoWrapRow() override;
    SatorinoWrapRow(const SatorinoWrapRow &) = delete;
    SatorinoWrapRow(SatorinoWrapRow &&) = delete;
    SatorinoWrapRow &operator=(const SatorinoWrapRow &) = delete;
    SatorinoWrapRow &operator=(SatorinoWrapRow &&) = delete;

    /// Returns how many items go on each line. There's at least one per line.
    static std::vector<int> split(const std::vector<int> &widths, int spacing,
                                  int available);

    void addItem(QLayoutItem *item) override;
    int count() const override;
    QLayoutItem *itemAt(int index) const override;
    QLayoutItem *takeAt(int index) override;

    Qt::Orientations expandingDirections() const override;
    QSize minimumSize() const override;
    QSize sizeHint() const override;
    void setGeometry(const QRect &rect) override;

private:
    struct Line {
        std::vector<QLayoutItem *> items;
        int width = 0;
        int height = 0;
    };

    std::vector<Line> lines(int available) const;
    /// Height of all lines without margins
    int heightAt(int available) const;
    int itemSpacing() const;

    std::vector<QLayoutItem *> items_;
    /// Without margins, or -1 before the first layout
    int availableWidth_ = -1;
};

}  // namespace chatterino

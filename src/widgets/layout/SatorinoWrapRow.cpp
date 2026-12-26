// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/layout/SatorinoWrapRow.hpp"

#include <QStyle>
#include <QWidget>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace chatterino {

namespace {

constexpr int LINE_SPACING = 4;

}  // namespace

SatorinoWrapRow::SatorinoWrapRow(QWidget *parent)
    : QLayout(parent)
{
}

SatorinoWrapRow::~SatorinoWrapRow()
{
    for (auto *item : this->items_)
    {
        delete item;
    }
}

std::vector<int> SatorinoWrapRow::split(const std::vector<int> &widths,
                                        int spacing, int available)
{
    std::vector<int> counts;
    int used = 0;
    for (const int width : widths)
    {
        if (counts.empty() || width > available - used - spacing)
        {
            counts.push_back(1);
            used = width;
        }
        else
        {
            ++counts.back();
            used += spacing + width;
        }
    }
    return counts;
}

void SatorinoWrapRow::addItem(QLayoutItem *item)
{
    this->items_.push_back(item);
    this->invalidate();
}

int SatorinoWrapRow::count() const
{
    return static_cast<int>(this->items_.size());
}

QLayoutItem *SatorinoWrapRow::itemAt(int index) const
{
    if (index < 0 || index >= this->count())
    {
        return nullptr;
    }
    return this->items_[static_cast<size_t>(index)];
}

QLayoutItem *SatorinoWrapRow::takeAt(int index)
{
    auto *item = this->itemAt(index);
    if (item != nullptr)
    {
        this->items_.erase(this->items_.begin() + index);
        this->invalidate();
    }
    return item;
}

Qt::Orientations SatorinoWrapRow::expandingDirections() const
{
    return {};
}

QSize SatorinoWrapRow::minimumSize() const
{
    int width = 0;
    for (const auto *item : this->items_)
    {
        if (!item->isEmpty())
        {
            width = std::max(width, item->sizeHint().width());
        }
    }
    const int available = this->availableWidth_ < 0
                              ? std::numeric_limits<int>::max()
                              : this->availableWidth_;
    const auto margins = this->contentsMargins();
    return {width + margins.left() + margins.right(),
            this->heightAt(available) + margins.top() + margins.bottom()};
}

QSize SatorinoWrapRow::sizeHint() const
{
    return this->minimumSize();
}

void SatorinoWrapRow::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);

    const auto area = rect.marginsRemoved(this->contentsMargins());
    const auto previous = this->minimumSize();
    this->availableWidth_ = std::max(0, area.width());

    const int spacing = this->itemSpacing();
    int y = area.y();
    for (const auto &line : this->lines(this->availableWidth_))
    {
        int x = area.x() + std::max(0, (area.width() - line.width) / 2);
        for (auto *item : line.items)
        {
            const auto size = item->sizeHint();
            item->setGeometry(
                {QPoint(x, y + ((line.height - size.height()) / 2)), size});
            x += size.width() + spacing;
        }
        y += line.height + LINE_SPACING;
    }

    // The width doesn't depend on the height, so this can't go on forever.
    if (auto *parent = this->parentWidget();
        parent != nullptr && previous != this->minimumSize())
    {
        parent->updateGeometry();
    }
}

std::vector<SatorinoWrapRow::Line> SatorinoWrapRow::lines(int available) const
{
    std::vector<QLayoutItem *> visible;
    std::vector<int> widths;
    for (auto *item : this->items_)
    {
        if (!item->isEmpty())
        {
            visible.push_back(item);
            widths.push_back(item->sizeHint().width());
        }
    }

    const int spacing = this->itemSpacing();
    std::vector<Line> lines;
    auto next = visible.cbegin();
    for (const int count : split(widths, spacing, available))
    {
        Line line;
        line.items.assign(next, next + count);
        next += count;
        line.width = spacing * (count - 1);
        for (const auto *item : line.items)
        {
            const auto size = item->sizeHint();
            line.width += size.width();
            line.height = std::max(line.height, size.height());
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

int SatorinoWrapRow::heightAt(int available) const
{
    int height = 0;
    for (const auto &line : this->lines(available))
    {
        height += line.height + (height > 0 ? LINE_SPACING : 0);
    }
    return height;
}

int SatorinoWrapRow::itemSpacing() const
{
    const auto *parent = this->parentWidget();
    if (parent == nullptr)
    {
        return 0;
    }
    // Same as in a QHBoxLayout
    return std::max(0, parent->style()->layoutSpacing(QSizePolicy::PushButton,
                                                      QSizePolicy::PushButton,
                                                      Qt::Horizontal));
}

}  // namespace chatterino

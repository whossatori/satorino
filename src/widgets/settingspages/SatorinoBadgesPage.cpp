// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/SatorinoBadgesPage.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QStringBuilder>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

using namespace chatterino;
using namespace chatterino::satorino;
using namespace Qt::StringLiterals;

constexpr int ICON_SIZE = 36;
constexpr QSize IMAGE_SIZE{72, 72};

constexpr int IMAGE_RETRIES = 3;

/// Shows a badge. Like in the badge picker of the chat input, the image loads
/// right away, even if the badge is scrolled out of view.
class BadgeIcon final : public QWidget
{
public:
    BadgeIcon(const QString &url, QWidget *parent)
        : QWidget(parent)
        , image_(url.isEmpty()
                     ? Image::getEmpty()
                     : Image::fromUrl(Url{url}, 0.5, IMAGE_SIZE))
    {
        this->setFixedSize(ICON_SIZE, ICON_SIZE);
        this->connections_.managedConnect(
            getApp()->getWindows()->layoutRequested, [this](Channel *) {
                this->refreshImage();
            });
        this->refreshImage();
    }

    /// Tries again if the image failed to load
    void retry()
    {
        if (!this->loaded_ && this->image_->isEmpty() &&
            this->retries_ < IMAGE_RETRIES)
        {
            this->retries_++;
            this->image_->retryIfFailed();
        }
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);

        const auto pixmap = this->image_->pixmapOrLoad();
        this->loaded_ = pixmap.has_value();
        if (pixmap)
        {
            painter.drawPixmap(this->rect(), *pixmap, pixmap->rect());
            return;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 30));
        painter.drawRoundedRect(this->rect(), 4, 4);
    }

private:
    void refreshImage()
    {
        if (!this->loaded_ && this->image_->pixmapOrLoad())
        {
            this->loaded_ = true;
            this->update();
        }
    }

    ImagePtr image_;
    bool loaded_ = false;
    int retries_ = 0;
    pajlada::Signals::SignalHolder connections_;
};

QLabel *makeText(const QString &text, QWidget *parent)
{
    auto *label = new SLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

/// The part of the list a badge is shown in
QString sectionOf(FarmStatus status)
{
    switch (status)
    {
        case FarmStatus::Ready:
        case FarmStatus::WaitingForDay:
        case FarmStatus::Finishing:
            return u"Available now"_s;
        case FarmStatus::Upcoming:
        case FarmStatus::Locked:
        case FarmStatus::TooLate:
            return u"Not available right now"_s;
        case FarmStatus::Owned:
            return u"You have these"_s;
    }
    return {};
}

int sectionOrder(FarmStatus status)
{
    switch (status)
    {
        case FarmStatus::Ready:
        case FarmStatus::WaitingForDay:
        case FarmStatus::Finishing:
            return 0;
        case FarmStatus::Upcoming:
        case FarmStatus::Locked:
        case FarmStatus::TooLate:
            return 1;
        case FarmStatus::Owned:
            return 2;
    }
    return 2;
}

QString describe(const BadgeFarmer::Item &item)
{
    QStringList parts{farmText(item.state)};
    if (item.state.status == FarmStatus::Ready && item.state.started)
    {
        parts.append(u"%1 of %2 minutes watched"_s
                         .arg(item.state.totalWatched())
                         .arg(item.state.totalRequired()));
    }
    else if (item.state.status == FarmStatus::Upcoming ||
             (item.state.status == FarmStatus::Ready && item.state.days > 1))
    {
        parts.append(u"%1 minutes in total"_s.arg(item.state.totalRequired()));
    }
    if (item.badge.categoryNames.size() == 1)
    {
        parts.append(item.badge.categoryNames.first());
    }
    return parts.join(u" \u00B7 "_s);
}

}  // namespace

namespace chatterino {

SatorinoBadgesPage::SatorinoBadgesPage()
{
    auto *layout = new QVBoxLayout(this);

    layout->addWidget(makeText(
        u"Earns Twitch's event badges for your current account by watching "
        "streams in the background, without opening them. Tick the badges you "
        "want. If you don't tick any, it goes for all of them."_s,
        this));

    this->enabled_ = new SCheckBox(u"Enable badge farmer"_s, this);
    layout->addWidget(this->enabled_);
    // clicked is only emitted for the user, not for setChecked.
    QObject::connect(this->enabled_, &QCheckBox::clicked, this,
                     &SatorinoBadgesPage::toggle);

    layout->addWidget(this->createCheckBox(
        u"Turn off when it's finished"_s,
        getSettings()->satorinoBadgeFarmerStopWhenDone,
        u"Turn this off to keep it on after the last badge. It then also "
        "earns badges that are released later."_s));

    this->status_ = makeText({}, this);
    layout->addWidget(this->status_);

    auto *buttons = new QHBoxLayout;
    auto *reload = new QPushButton(u"Refresh"_s, this);
    this->clear_ = new QPushButton(u"Untick all"_s, this);
    buttons->addWidget(reload);
    buttons->addWidget(this->clear_);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    QObject::connect(reload, &QPushButton::clicked, this, [] {
        if (auto *farmer = BadgeFarmer::instance())
        {
            farmer->refresh();
        }
    });
    QObject::connect(this->clear_, &QPushButton::clicked, this, [] {
        getSettings()->satorinoBadgeFarmerBadges = QStringList{};
    });

    this->empty_ = makeText(u"Loading badges..."_s, this);
    layout->addWidget(this->empty_);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget(scroll);
    // Styled like the general settings
    content->setObjectName(u"generalSettingsScrollContent"_s);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    this->list_ = new QWidget(content);
    this->listLayout_ = new QVBoxLayout(this->list_);
    this->listLayout_->setContentsMargins(0, 0, 8, 0);
    contentLayout->addWidget(this->list_);
    contentLayout->addStretch(1);
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    getSettings()->satorinoBadgeFarmerEnabled.connect(
        [this](const bool &value, auto) {
            this->enabled_->setChecked(value);
            this->refresh();
        },
        this->managedConnections_);
    getSettings()->satorinoBadgeFarmerBadges.connect(
        [this] {
            this->updateSelection();
        },
        this->managedConnections_, false);
    if (auto *farmer = BadgeFarmer::instance())
    {
        this->managedConnections_.managedConnect(farmer->changed, [this] {
            if (this->isVisible())
            {
                this->refresh();
            }
        });
    }
}

SatorinoBadgesPage::~SatorinoBadgesPage()
{
    if (auto *farmer = BadgeFarmer::instance())
    {
        farmer->setVisible(false);
    }
}

void SatorinoBadgesPage::showEvent(QShowEvent *event)
{
    SettingsPage::showEvent(event);
    if (auto *farmer = BadgeFarmer::instance())
    {
        farmer->setVisible(true);
    }
    this->refresh();
}

void SatorinoBadgesPage::hideEvent(QHideEvent *event)
{
    SettingsPage::hideEvent(event);
    if (auto *farmer = BadgeFarmer::instance())
    {
        farmer->setVisible(false);
    }
}

void SatorinoBadgesPage::toggle(bool enable)
{
    auto *farmer = BadgeFarmer::instance();
    if (farmer == nullptr)
    {
        this->enabled_->setChecked(false);
        return;
    }
    if (!enable)
    {
        farmer->disable();
        return;
    }

    auto *warning = new QMessageBox(this);
    warning->setAttribute(Qt::WA_DeleteOnClose);
    warning->setIcon(QMessageBox::Warning);
    warning->setWindowTitle(u"satorino - Badge farmer"_s);
    warning->setTextFormat(Qt::PlainText);
    warning->setText(u"Turn on the badge farmer at your own risk?"_s);
    warning->setInformativeText(
        u"It tells Twitch that you're watching streams that you don't have "
        "open. Twitch doesn't support this and it may break their rules. They "
        "could take the badges away again, or suspend your account.\n\n"
        "It uses the account that's selected in satorino, and may count as a "
        "viewer in the streams it watches."_s);
    auto *accept = warning->addButton(u"Turn on"_s, QMessageBox::AcceptRole);
    auto *cancel = warning->addButton(QMessageBox::Cancel);
    warning->setDefaultButton(cancel);
    warning->setEscapeButton(cancel);
    QObject::connect(warning, &QMessageBox::finished, this,
                     [this, warning, accept] {
                         auto *farmer = BadgeFarmer::instance();
                         if (farmer != nullptr &&
                             warning->clickedButton() == accept)
                         {
                             farmer->enable();
                         }
                         // Also undoes the tick if it was cancelled
                         this->enabled_->setChecked(
                             getSettings()->satorinoBadgeFarmerEnabled);
                     });
    warning->open();
}

void SatorinoBadgesPage::refresh()
{
    const auto *farmer = BadgeFarmer::instance();
    if (farmer == nullptr)
    {
        return;
    }

    const auto status = farmer->status();
    if (!status.isEmpty())
    {
        this->status_->setText(status);
    }
    else
    {
        this->status_->setText(getSettings()->satorinoBadgeFarmerEnabled
                                   ? u"Starting..."_s
                                   : u"Turned off"_s);
    }

    // Show the badges once everything about them is known, so that they don't
    // jump between the sections.
    const bool loading = farmer->isLoading();
    this->empty_->setVisible(loading);
    this->list_->setVisible(!loading);
    if (loading)
    {
        return;
    }

    std::vector<const BadgeFarmer::Item *> items;
    for (const auto &item : farmer->items())
    {
        items.push_back(&item);
    }
    std::ranges::stable_sort(items, {}, [](const auto *item) {
        return sectionOrder(item->state.status);
    });

    QStringList layoutKeys;
    for (const auto *item : items)
    {
        layoutKeys.append(sectionOf(item->state.status) % u'/' %
                          item->badge.key);
    }
    if (layoutKeys != this->layoutKeys_)
    {
        this->layoutKeys_ = layoutKeys;
        this->rebuildRows(items);
    }

    // The rows are in the same order.
    const auto active = farmer->activeKey();
    for (size_t i = 0; i < this->rows_.size() && i < items.size(); i++)
    {
        const auto &item = *items[i];
        auto text = describe(item);
        if (item.badge.key == active)
        {
            text = u"Watching now \u00B7 "_s % text;
        }
        const auto &row = this->rows_[i];
        row.info->setText(text);
        row.retryImage();
        row.progress->setRange(0, std::max(1, item.state.totalRequired()));
        row.progress->setValue(item.state.totalWatched());
    }
}

void SatorinoBadgesPage::rebuildRows(
    const std::vector<const BadgeFarmer::Item *> &items)
{
    this->rows_.clear();
    while (auto *child = this->listLayout_->takeAt(0))
    {
        if (auto *widget = child->widget())
        {
            widget->hide();
            widget->deleteLater();
        }
        delete child;
    }

    QString section;
    for (const auto *item : items)
    {
        if (const auto name = sectionOf(item->state.status); name != section)
        {
            section = name;
            auto *title = makeText(name, this->list_);
            title->setStyleSheet(u"font-weight: bold; margin-top: 8px;"_s);
            this->listLayout_->addWidget(title);
        }
        this->addRow(*item);
    }
    this->updateSelection();
}

void SatorinoBadgesPage::addRow(const BadgeFarmer::Item &item)
{
    const auto &badge = item.badge;
    auto *widget = new QWidget(this->list_);
    auto *layout = new QHBoxLayout(widget);
    layout->setContentsMargins(0, 4, 0, 4);
    layout->setSpacing(10);

    auto title = badge.title;
    // A single ampersand would be a shortcut.
    title.replace(u"&"_s, u"&&"_s);
    auto *selected = new SCheckBox(title, widget);
    selected->setEnabled(item.state.status != FarmStatus::Owned);
    if (!badge.description.isEmpty())
    {
        widget->setToolTip(u"<qt>"_s % badge.description.toHtmlEscaped() %
                           u"</qt>");
    }

    auto *info = makeText({}, widget);
    info->setStyleSheet(u"color: #aaa;"_s);

    auto *progress = new QProgressBar(widget);
    progress->setTextVisible(false);
    progress->setFixedHeight(8);
    progress->setAccessibleName(badge.title);
    progress->setStyleSheet(
        u"QProgressBar { background: #3a3a3a; border: none; "
        "border-radius: 4px; }"
        "QProgressBar::chunk { background: #9147ff; border-radius: 4px; }"_s);

    auto *column = new QVBoxLayout;
    column->setSpacing(4);
    column->addWidget(selected);
    column->addWidget(info);
    column->addWidget(progress);

    auto *icon = new BadgeIcon(badge.image, widget);
    layout->addWidget(icon, 0, Qt::AlignTop);
    layout->addLayout(column, 1);
    this->listLayout_->addWidget(widget);

    QObject::connect(selected, &QCheckBox::clicked, this,
                     [this, key = badge.key](bool checked) {
                         this->saveSelection(key, checked);
                     });
    this->rows_.push_back({
        .key = badge.key,
        .selected = selected,
        .info = info,
        .progress = progress,
        .retryImage =
            [icon] {
                icon->retry();
            },
    });
}

void SatorinoBadgesPage::updateSelection()
{
    const auto selected = getSettings()->satorinoBadgeFarmerBadges.getValue();
    for (const auto &row : this->rows_)
    {
        row.selected->setChecked(selected.contains(row.key));
    }
    this->clear_->setEnabled(!selected.isEmpty());
}

void SatorinoBadgesPage::saveSelection(const QString &key, bool selected)
{
    auto keys = getSettings()->satorinoBadgeFarmerBadges.getValue();
    keys.removeAll(key);
    if (selected)
    {
        keys.append(key);
    }
    getSettings()->satorinoBadgeFarmerBadges = keys;
}

}  // namespace chatterino

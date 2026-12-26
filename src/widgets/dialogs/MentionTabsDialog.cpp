// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/MentionTabsDialog.hpp"

#include "controllers/highlights/types/AnyHighlight.hpp"
#include "controllers/highlights/types/Common.hpp"
#include "singletons/Settings.hpp"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <utility>
#include <variant>

namespace chatterino {

namespace {

constexpr int SOURCE_ROLE = Qt::UserRole;

}  // namespace

MentionTabsDialog::MentionTabsDialog(QWidget *parent)
    : QDialog(parent)
    , tabs_(satorino::parseMentionTabs(getSettings()->satorinoMentionTabs))
    , list_(new QListWidget(this))
    , add_(new QPushButton("Add", this))
    , remove_(new QPushButton("Remove", this))
    , name_(new QLineEdit(this))
    , sources_(new QTreeWidget(this))
{
    this->setWindowTitle("Mentions tabs");
    this->setMinimumSize(560, 420);

    auto *layout = new QVBoxLayout(this);
    auto *description = new QLabel(
        "Choose which highlights go into each tab. They won't show in "
        "/mentions anymore. Messages that mention you stay in /mentions unless "
        "a tab includes them. New highlights are made in Settings, under "
        "Highlights.",
        this);
    description->setWordWrap(true);
    layout->addWidget(description);

    auto *columns = new QHBoxLayout;
    layout->addLayout(columns, 1);

    auto *left = new QVBoxLayout;
    columns->addLayout(left, 1);
    left->addWidget(this->list_, 1);
    auto *listButtons = new QHBoxLayout;
    listButtons->addWidget(this->add_);
    listButtons->addWidget(this->remove_);
    left->addLayout(listButtons);

    auto *right = new QVBoxLayout;
    columns->addLayout(right, 2);
    this->name_->setPlaceholderText("Name");
    this->name_->setAccessibleName("Tab name");
    this->name_->setMaxLength(50);
    right->addWidget(this->name_);
    this->sources_->setHeaderHidden(true);
    this->sources_->setAccessibleName("Highlights in this tab");
    right->addWidget(this->sources_, 1);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, this,
                     &MentionTabsDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                     &QDialog::reject);

    this->buildSources();
    for (const auto &tab : std::as_const(this->tabs_))
    {
        this->list_->addItem(tab.name);
    }

    QObject::connect(this->add_, &QPushButton::clicked, this,
                     &MentionTabsDialog::addTab);
    QObject::connect(this->remove_, &QPushButton::clicked, this,
                     &MentionTabsDialog::removeTab);
    QObject::connect(this->list_, &QListWidget::currentRowChanged, this,
                     &MentionTabsDialog::showCurrentTab);
    QObject::connect(this->name_, &QLineEdit::textEdited, this,
                     [this](const QString &text) {
                         const auto row = this->list_->currentRow();
                         if (row >= 0 && row < this->tabs_.size())
                         {
                             this->tabs_[row].name = text;
                             this->list_->item(row)->setText(text);
                         }
                     });
    QObject::connect(this->sources_, &QTreeWidget::itemChanged, this,
                     &MentionTabsDialog::updateSources);

    this->list_->setCurrentRow(this->tabs_.isEmpty() ? -1 : 0);
    this->showCurrentTab();
}

void MentionTabsDialog::accept()
{
    // Tabs without a name wouldn't be loaded again.
    for (auto &tab : this->tabs_)
    {
        if (tab.name.trimmed().isEmpty())
        {
            tab.name = "Highlights";
        }
    }
    getSettings()->satorinoMentionTabs =
        satorino::serializeMentionTabs(this->tabs_);
    QDialog::accept();
}

void MentionTabsDialog::addTab()
{
    if (this->tabs_.size() >= satorino::MAX_MENTION_TABS)
    {
        return;
    }
    this->tabs_.push_back(satorino::MentionTab{
        .id = satorino::mentionTabId(),
        .name = "New tab",
        .sources = {},
    });
    this->list_->addItem(this->tabs_.back().name);
    this->list_->setCurrentRow(this->list_->count() - 1);
    this->name_->setFocus();
    this->name_->selectAll();
}

void MentionTabsDialog::removeTab()
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= this->tabs_.size())
    {
        return;
    }
    {
        // Rows and tabs must match before the next tab is shown.
        const QSignalBlocker blocker(this->list_);
        this->tabs_.removeAt(row);
        delete this->list_->takeItem(row);
    }
    this->showCurrentTab();
}

void MentionTabsDialog::showCurrentTab()
{
    const auto row = this->list_->currentRow();
    const bool valid = row >= 0 && row < this->tabs_.size();
    const auto tab = valid ? this->tabs_[row] : satorino::MentionTab{};

    this->add_->setEnabled(this->tabs_.size() < satorino::MAX_MENTION_TABS);
    this->remove_->setEnabled(valid);
    this->name_->setEnabled(valid);
    this->name_->setText(tab.name);
    this->sources_->setEnabled(valid);

    const QSignalBlocker blocker(this->sources_);
    for (QTreeWidgetItemIterator it(this->sources_); *it != nullptr; ++it)
    {
        const auto source = (*it)->data(0, SOURCE_ROLE).toString();
        (*it)->setCheckState(
            0, tab.sources.contains(source) ? Qt::Checked : Qt::Unchecked);
    }
}

void MentionTabsDialog::updateSources()
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= this->tabs_.size())
    {
        return;
    }

    // Keep sources that aren't listed, e.g. from a highlight that's gone.
    auto &sources = this->tabs_[row].sources;
    for (QTreeWidgetItemIterator it(this->sources_); *it != nullptr; ++it)
    {
        const auto source = (*it)->data(0, SOURCE_ROLE).toString();
        sources.removeAll(source);
        if ((*it)->checkState(0) == Qt::Checked)
        {
            sources.push_back(source);
        }
    }
}

void MentionTabsDialog::buildSources()
{
    using namespace highlights;

    const auto items = getSettings()->sharedHighlights.readOnly();

    const auto addGroup = [&]<typename T>(const QString &name) {
        auto *group = this->addSource(nullptr, name, T::TYPE.toString());
        group->setToolTip(0, "Includes the ones you add later");
        for (const auto &highlight : *items)
        {
            if (std::holds_alternative<T>(highlight))
            {
                this->addSource(group, getName(highlight),
                                getID(highlight).toString());
            }
        }
        group->setExpanded(true);
    };
    addGroup.template operator()<MessageHighlight>("All phrases");
    this->addSource(nullptr, "Phrases of single channels",
                    satorino::CHANNEL_PHRASE_SOURCE.toString());
    addGroup.template operator()<BadgeHighlight>("All badges");
    addGroup.template operator()<UserHighlight>("All users");
    addGroup.template operator()<FilterHighlight>("All filters");

    for (const auto &highlight : *items)
    {
        if (!isUserDefined(highlight) &&
            !std::holds_alternative<InvalidHighlight>(highlight))
        {
            this->addSource(nullptr, getName(highlight),
                            getID(highlight).toString());
        }
    }
}

QTreeWidgetItem *MentionTabsDialog::addSource(QTreeWidgetItem *parent,
                                              const QString &name,
                                              const QString &source)
{
    auto *item = parent != nullptr ? new QTreeWidgetItem(parent)
                                   : new QTreeWidgetItem(this->sources_);
    item->setText(0, name);
    item->setData(0, SOURCE_ROLE, source);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                   Qt::ItemIsUserCheckable);
    item->setCheckState(0, Qt::Unchecked);
    return item;
}

}  // namespace chatterino

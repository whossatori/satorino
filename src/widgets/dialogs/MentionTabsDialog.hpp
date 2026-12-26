// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "controllers/highlights/MentionTabData.hpp"

#include <QDialog>
#include <QVector>

class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace chatterino {

/// Lets the user create mentions tabs and choose what goes into them.
class MentionTabsDialog final : public QDialog
{
public:
    explicit MentionTabsDialog(QWidget *parent = nullptr);

    void accept() override;

private:
    void addTab();
    void removeTab();
    /// Shows the selected tab's name and sources
    void showCurrentTab();
    void updateSources();
    void buildSources();
    QTreeWidgetItem *addSource(QTreeWidgetItem *parent, const QString &name,
                               const QString &source);

    QVector<satorino::MentionTab> tabs_;

    QListWidget *list_;
    QPushButton *add_;
    QPushButton *remove_;
    QLineEdit *name_;
    QTreeWidget *sources_;
};

}  // namespace chatterino

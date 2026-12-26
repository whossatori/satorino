// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "controllers/badges/BadgeFarmer.hpp"
#include "widgets/settingspages/SettingsPage.hpp"

#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QCheckBox;
class QHideEvent;
class QLabel;
class QProgressBar;
class QPushButton;
class QShowEvent;
class QVBoxLayout;

namespace chatterino {

/// Settings and progress of the badge farmer
class SatorinoBadgesPage final : public SettingsPage
{
public:
    SatorinoBadgesPage();
    ~SatorinoBadgesPage() override;

    SatorinoBadgesPage(const SatorinoBadgesPage &) = delete;
    SatorinoBadgesPage &operator=(const SatorinoBadgesPage &) = delete;
    SatorinoBadgesPage(SatorinoBadgesPage &&) = delete;
    SatorinoBadgesPage &operator=(SatorinoBadgesPage &&) = delete;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct Row {
        QString key;
        QCheckBox *selected{};
        QLabel *info{};
        QProgressBar *progress{};
        std::function<void()> retryImage;
    };

    /// Asks before turning the farmer on
    void toggle(bool enable);
    void refresh();
    void rebuildRows(
        const std::vector<const satorino::BadgeFarmer::Item *> &items);
    void addRow(const satorino::BadgeFarmer::Item &item);
    void updateSelection();
    void saveSelection(const QString &key, bool selected);

    QCheckBox *enabled_{};
    QLabel *status_{};
    QLabel *empty_{};
    QPushButton *clear_{};
    QWidget *list_{};
    QVBoxLayout *listLayout_{};
    /// Describes the rows, to only rebuild them if they changed
    QStringList layoutKeys_;
    std::vector<Row> rows_;
};

}  // namespace chatterino

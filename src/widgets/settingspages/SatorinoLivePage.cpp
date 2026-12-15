// SPDX-FileCopyrightText: 2026 whossatori <satoriyoxi@gmail.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/SatorinoPage.hpp"

#include "Application.hpp"
#include "controllers/notifications/NotificationController.hpp"
#include "controllers/notifications/NotificationModel.hpp"
#include "singletons/Settings.hpp"
#include "util/SatorinoLive.hpp"
#include "util/Twitch.hpp"
#include "widgets/helper/EditableModelView.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/SettingWidget.hpp"
#include "widgets/settingspages/SatorinoGamePicker.hpp"

#include <QCheckBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>  // satorino: direct widget dependencies, independent of PCH
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>
#include <QWidget>

#include <tuple>  // satorino: std::ignore

namespace chatterino {

void SatorinoPage::addLiveStatus(GeneralPageView &layout)
{
    layout.addTitle("Live status");
    layout.addDescription("Notifications work only while satorino is running, "
                          "including for streamers without an open tab.");
    layout.addWidget(new SatorinoGamePicker(this),
                     {"Games to highlight", "Search games", "Selected games",
                      "game", "category", "colour", "live"});

    SettingWidget::checkbox("Show highlighted games as a star instead of a dot",
                            getSettings()->satorinoLiveGameStar)
        ->setTooltip(
            "Matching live games use a five-point star; turn this off "
            "for a full-size coloured dot. "
            "Both use the selected game's colour swatch. Other live "
            "tabs keep the stock dot. The chosen colour is used exactly.")
        ->addKeywords({"star", "dot", "icon", "game", "live status"})
        ->addTo(layout);

    layout.addSubtitle("Live notifications");
    // satorino: the manual list always remains active.
    SettingWidget::checkbox("Notify for all open channels",
                            getSettings()->satorinoLiveAllOpen)
        ->setTooltip("Include Twitch channels in every open tab and window, "
                     "in addition to the selected channels below. The first "
                     "status is silent.")
        ->addTo(layout);
    layout.addDescription("Shared with Notifications -> Selected Channels.");
    auto *watch = new EditableModelView(
        getApp()->getNotifications()->createModel(nullptr, Platform::Twitch));
    watch->setTitles({"Streamer"});
    watch->setValidationRegexp(twitchUserNameRegexp());
    watch->getTableView()->horizontalHeader()->setSectionResizeMode(
        0, QHeaderView::Stretch);
    watch->setMaximumHeight(180);
    std::ignore = watch->addButtonPressed.connect([] {
        getApp()->getNotifications()->addChannelNotification("channel",
                                                             Platform::Twitch);
    });
    layout.addWidget(watch, {"streamers to watch", "watched", "live status",
                             "notifications", "closed tabs"});
    SettingWidget::checkbox(
        "Desktop notification when a watched streamer goes live",
        getSettings()->satorinoLiveDesktop)
        ->setTooltip(
            "Use the existing desktop notification backend for offline-to-live "
            "transitions after the streamer has been seen offline. "
            "Works only while satorino is running and subject to "
            "OS permissions. When off, the existing Notifications settings "
            "still control desktop alerts.")
        ->addKeywords({"live status", "watched", "toast", "desktop"})
        ->addTo(layout);
    SettingWidget::checkbox("Enable Discord webhook",
                            getSettings()->satorinoLiveDiscordEnabled)
        ->setTooltip(
            "Sign in to Twitch and leave Satorino running. The first "
            "status establishes a silent baseline for every event.")
        ->addKeywords({"live status", "Discord", "webhook"})
        ->addTo(layout);

    // satorino: event switches are independent of the master and desktop.
    SettingWidget::checkbox("Discord: went live", getSettings()->satorinoDiscordGoLive)
        ->addTo(layout);
    SettingWidget::checkbox("Discord: title changed", getSettings()->satorinoDiscordTitle)
        ->setTooltip("Send the last title after a minute without changes.")
        ->addTo(layout);
    SettingWidget::checkbox("Discord: went offline", getSettings()->satorinoDiscordOffline)
        ->addTo(layout);

    auto *group = new QWidget;
    auto *box = new QVBoxLayout(group);
    box->setContentsMargins(0, 0, 0, 0);
    auto *endpoint = new QLineEdit;
    endpoint->setEchoMode(QLineEdit::Password);
    endpoint->setToolTip(
        "Anyone with this URL can post to that Discord channel. It is stored "
        "in your local settings file. Only HTTPS discord.com/discordapp.com "
        "webhook endpoints (including ptb/canary) are accepted.");
    getSettings()->satorinoLiveDiscordUrl.connect(
        [endpoint](const QString &value) {
            if (endpoint->text() != value)
                endpoint->setText(value);
        },
        this->managedConnections_);
    auto *show = new QCheckBox("Show URL");
    QObject::connect(show, &QCheckBox::toggled, endpoint,
                     [endpoint](bool visible) {
                         endpoint->setEchoMode(visible ? QLineEdit::Normal
                                                       : QLineEdit::Password);
                     });
    box->addWidget(show);

    const auto pingField = [this](auto &setting) {
        auto *field = new QLineEdit;
        field->setPlaceholderText("Optional");
        field->setToolTip("One Discord user ID, <@ID>, <@&ID>, @here or @everyone. "
                          "Leave empty for no ping.");
        setting.connect([field](const QString &value) {
            if (field->text() != value)
            {
                field->setText(value);
            }
        }, this->managedConnections_);
        return field;
    };
    auto *live = pingField(getSettings()->satorinoLiveDiscordUserId);
    auto *title = pingField(getSettings()->satorinoDiscordTitlePing);
    auto *offline = pingField(getSettings()->satorinoDiscordOfflinePing);

    auto *fields = new QGridLayout;
    const auto addField = [fields](int row, int column, const QString &text,
                                   QLineEdit *field) {
        auto *label = new QLabel(text);
        label->setBuddy(field);
        fields->addWidget(label, row, column);
        fields->addWidget(field, row + 1, column);
        fields->setColumnStretch(column, 1);
    };
    addField(0, 0, "Discord webhook URL", endpoint);
    addField(0, 1, "Go-live and test ping", live);
    addField(2, 0, "Title change ping", title);
    addField(2, 1, "Offline ping", offline);
    box->addLayout(fields);

    auto *status = new QLabel;
    status->setWordWrap(true);
    auto save = [endpoint, live, title, offline, status] {
        const auto value = endpoint->text().trimmed();
        if (!value.isEmpty() && !satorino::discordWebhookValid(value))
        {
            status->setText("Invalid Discord webhook URL. Use an HTTPS Discord "
                            "webhook endpoint.");
            return false;
        }
        for (auto *field : {live, title, offline})
        {
            if (!satorino::discordPingValid(field->text()))
            {
                status->setText("Use one user ID, <@ID>, <@&ID>, @here or "
                                "@everyone per ping, or leave it empty.");
                return false;
            }
        }
        getSettings()->satorinoLiveDiscordUrl.setValue(value);
        getSettings()->satorinoLiveDiscordUserId.setValue(live->text().trimmed());
        getSettings()->satorinoDiscordTitlePing.setValue(title->text().trimmed());
        getSettings()->satorinoDiscordOfflinePing.setValue(offline->text().trimmed());
        status->clear();
        return true;
    };
    for (auto *field : {endpoint, live, title, offline})
    {
        QObject::connect(field, &QLineEdit::editingFinished, this, [save] {
            save();
        });
    }
    auto *test = new QPushButton("Send test message");
    box->addWidget(test, 0, Qt::AlignHCenter);
    box->addWidget(status);
    QObject::connect(test, &QPushButton::clicked, this, [save, test, status] {
        if (!save())
            return;
        test->setEnabled(false);
        status->setText("Sending test message...");
        getApp()->getNotifications()->testSatorinoWebhook(
            [status = QPointer<QLabel>(status),
             test = QPointer<QPushButton>(test)](const QString &message) {
                if (status)
                    status->setText(message);
                if (test)
                    test->setEnabled(true);
            });
    });
    layout.addWidget(
        group, {"live status", "Discord", "webhook", "URL", "Discord user ID",
                "ping", "test message", "notification"});
}

}  // namespace chatterino

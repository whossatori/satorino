// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/SatorinoPage.hpp"

#include "controllers/emotes/EmotePriority.hpp"
#include "player/PlaylistRequest.hpp"
#include "singletons/Settings.hpp"
#include "Application.hpp"  // satorino: GUI status snapshot
#include "singletons/WindowManager.hpp"
#include "util/SeventvCdn.hpp"
#include "widgets/dialogs/HiddenBadgesDialog.hpp"
#include "widgets/dialogs/MentionTabsDialog.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/SettingWidget.hpp"

#include <QComboBox>
#include <QFrame>
#include <QShowEvent>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QColor>
#include <QPalette>
#include <QSizePolicy>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace chatterino {

SatorinoPage::SatorinoPage()
{
    auto *outer = new QVBoxLayout;
    auto *inner = new QHBoxLayout;
    auto *view = GeneralPageView::withNavigation(this);
    this->view_ = view;

    inner->addWidget(view);
    auto *frame = new QFrame;
    frame->setLayout(inner);
    outer->addWidget(frame);
    this->setLayout(outer);

    this->initLayout(*view);
    this->raidStatusTimer_.setInterval(1000);
    QObject::connect(&this->raidStatusTimer_, &QTimer::timeout, this,
                     &SatorinoPage::refreshRaidStatus);
}

bool SatorinoPage::filterElements(const QString &query)
{
    if (this->view_)
    {
        return this->view_->filterElements(query) || query.isEmpty();
    }

    return false;
}

void SatorinoPage::initLayout(GeneralPageView &layout)
{
    layout.addTitle("Updates");
    SettingWidget::checkbox("Automatically update on launch",
                            getSettings()->satorinoAutoUpdate)
        ->setTooltip(
            "Check for Satorino releases when starting an installed build "
            "or an AppImage.")
        ->addTo(layout);
    layout.addTitle("Tabs");
    SettingWidget::checkbox("Tab scroll", getSettings()->satorinoTabScroll)
        ->setTooltip("Shows all tabs in one row that you scroll with the mouse "
                     "wheel.")
        ->addTo(layout);
    // satorino: see DraggablePopup::createPinButton
    layout.addTitle("Windows");
    SettingWidget::checkbox("Pin windows when they open",
                            getSettings()->satorinoAutoPinWindows)
        ->setTooltip("Polls, predictions, rewards, usercards and other windows "
                     "with a pin button stay open when you click somewhere "
                     "else. You can still unpin each one.")
        ->addKeywords({"pin", "popup", "usercard", "poll", "prediction",
                       "rewards"})
        ->addTo(layout);
    layout.addTitle("Appearance");
    // satorino: scoped to the initiating split.
    SettingWidget::checkbox("Show one message when reloading emotes and badges",
                            getSettings()->satorinoOneReloadMessage)
        ->addTo(layout);
    // satorino: usercard window shape.
    SettingWidget::checkbox("Rounded usercard corners",
                            getSettings()->roundedUsercardCorners)
        ->setTooltip("Available on Windows 11 and frameless X11 usercards.")
        ->addTo(layout);
    SettingWidget::checkbox("Show profile banner on usercards",
                            getSettings()->satorinoUsercardBanner)
        ->setTooltip("Show the user's Twitch banner behind the top of "
                     "the usercard. Hidden with usercard avatars in streamer mode.")
        ->addKeywords({"usercard", "banner", "Twitch"})
        ->addTo(layout);
    SettingWidget::checkbox("Show live stream previews on tab hover",
                            getSettings()->satorinoTabStreamPreview)
        ->setTooltip("Show the stream header preview without switching tabs.")
        ->addTo(layout);
    SettingWidget::checkbox("Animated title paint",
                            getSettings()->satorinoAnimatedTitlePaint)
        ->setTooltip("Fill the main window title with the animated satorino "
                     "paint. Turning this off stops its animation timer.")
        ->addTo(layout);
    // satorino: 7TV paints instead of the default animation.
    SettingWidget::checkbox("Use my 7TV paint for the title",
                            getSettings()->satorinoTitleOwnPaint)
        ->setTooltip("The title follows the 7TV paint you have equipped. "
                     "Without one, it uses the custom paint below or the "
                     "satorino paint.")
        ->addKeywords({"7TV", "paint", "title"})
        ->conditionallyEnabledBy(getSettings()->satorinoAnimatedTitlePaint)
        ->addTo(layout);
    SettingWidget::lineEdit("Custom title paint ID",
                            getSettings()->satorinoTitlePaintId,
                            "7TV paint ID or link")
        ->setTooltip("Paste a 7TV paint ID to use it for the title. Leave it "
                     "empty for the satorino paint, which also stays if the "
                     "ID can't be found.")
        ->addKeywords({"7TV", "paint", "title"})
        ->conditionallyEnabledBy(getSettings()->satorinoAnimatedTitlePaint)
        ->addTo(layout);
    layout.addTitle("Emote popup");
    SettingWidget::checkbox("Split sub emotes by tier",
                            getSettings()->satorinoSplitSubEmotesByTier)
        ->addKeywords({"Twitch", "follower", "emote popup"})
        ->addTo(layout);
    SettingWidget::dropdown("Animated and static sub emotes",
                            getSettings()->satorinoSubEmoteFormatLayout)
        ->addKeywords({"Twitch", "follower", "emote popup", "format"})
        ->addTo(layout);
    this->addEmotePriority(layout);

    layout.addTitle("7TV images");
    {
        auto &setting = getSettings()->satorinoSevenTVCDNUrl;
        auto *group = new QWidget;
        auto *column = new QVBoxLayout(group);
        column->setContentsMargins(0, 0, 0, 0);
        auto *row = new QHBoxLayout;
        auto *label = new QLabel("7TV CDN URL", group);
        auto *provider = new QComboBox(group);
        provider->setAccessibleName("7TV image provider");
        provider->setFocusPolicy(Qt::StrongFocus);
        provider->addItem("7TV (original)", QStringLiteral(""));
        provider->addItem("cdn.lilb.dev (default)", setting.getDefaultValue());
        const int custom = provider->count();
        provider->addItem("Custom");

        auto *edit = new QLineEdit(group);
        edit->setPlaceholderText("cdn.7tv.app (original)");
        edit->setClearButtonEnabled(true);
        label->setBuddy(edit);
        auto *reset = new QPushButton("Reset", group);
        reset->setAutoDefault(false);
        row->addWidget(label);
        row->addWidget(provider);
        row->addWidget(edit, 1);
        row->addWidget(reset);
        column->addLayout(row);
        group->setToolTip("HTTPS mirror: https://cdn.example.com\n"
                          "Proxy: https://proxy.example.com/?url={url}");

        auto *error = new QLabel("Enter a valid HTTPS mirror or proxy URL with "
                                 "one {url} placeholder.",
                                 group);
        error->setWordWrap(true);
        error->hide();
        column->addWidget(error);
        for (const auto *text :
             {"Leave empty for the original 7TV CDN. Requires restart.",
              "The selected server can see your IP address and which images you "
              "load."})
        {
            auto *note = new QLabel(text, group);
            note->setWordWrap(true);
            column->addWidget(note);
        }

        // The URL is the only persisted value. Existing profiles select their
        // matching preset automatically, including when settings are restored.
        const auto display = [provider, custom, edit,
                              error](const QString &value) {
            const int index = provider->findData(value);
            provider->setCurrentIndex(index < 0 ? custom : index);
            edit->setText(value);
            error->setVisible(!seventv::parseCdnConfig(value));
        };
        setting.connect(display, this->managedConnections_);

        const auto save = [&setting, display, error](const QString &value) {
            if (!seventv::parseCdnConfig(value))
            {
                error->show();
                return;
            }
            // Freeze the old value even if no images have loaded yet.
            seventv::activeCdnConfig();
            const auto trimmed = value.trimmed();
            if (setting.getValue() == trimmed)
            {
                display(trimmed);
                return;
            }
            setting.setValue(trimmed);
        };
        QObject::connect(provider, &QComboBox::activated, group,
                         [provider, custom, edit, save](int index) {
                             if (index == custom)
                             {
                                 edit->setFocus();
                                 edit->selectAll();
                                 return;
                             }
                             save(provider->itemData(index).toString());
                         });
        QObject::connect(edit, &QLineEdit::textEdited, group,
                         [provider, custom, error] {
                             provider->setCurrentIndex(custom);
                             error->hide();
                         });
        QObject::connect(edit, &QLineEdit::editingFinished, group,
                         [edit, save] {
                             save(edit->text());
                         });
        QObject::connect(reset, &QPushButton::clicked, group, [save, &setting] {
            save(setting.getDefaultValue());
        });
        layout.addWidget(group,
                         {"7TV CDN URL", "proxy", "mirror", "images", "emotes",
                          "cdn.lilb.dev", "custom", "cache"});
    }

    layout.addTitle("Chat");
    SettingWidget::dropdown("Community gift subs",
                            getSettings()->satorinoGiftSubsDisplay)
        ->setTooltip("Choose how Twitch community gift batches appear in chat.")
        ->addKeywords({"Twitch", "gifted subs", "compress", "recipients"})
        ->addTo(layout);
    SettingWidget::checkbox("Use the new Twitch chat connection (WebSocket)",
                            getSettings()->satorinoChatWebSocket)
        ->setTooltip("Twitch sometimes holds back messages for a few seconds "
                     "on the old connection, and then sends them all at once. "
                     "Turn this off to go back to the old one. Chat reconnects "
                     "right away.")
        ->addKeywords({"websocket", "irc", "connection", "lag", "delay",
                       "pause", "freeze", "Twitch"})
        ->addTo(layout);
    SettingWidget::dropdown(
        "Steady chat flow", getSettings()->satorinoChatSteadyFlow,
        {{"Off", "0"},
         {"Wait up to 1 second", "1000"},
         {"Wait up to 2 seconds", "2000"},
         {"Wait up to 3 seconds", "3000"},
         {"Wait up to 5 seconds (steadiest)", "5000"}})
        ->setTooltip("Some fast chats arrive in big bursts with silence in "
                     "between. This spreads them out, so that chat keeps "
                     "moving. Your own messages are always shown right away, "
                     "and slower chats are barely delayed.")
        ->addKeywords({"smooth", "burst", "stream", "continuous", "delay",
                       "speed", "fast", "lag"})
        ->addTo(layout);
    SettingWidget::checkbox("Show my messages if Twitch loses them",
                            getSettings()->satorinoChatShowSent)
        ->setTooltip("In very fast chats, Twitch sometimes accepts a message "
                     "but never shows it in chat. Your message then appears "
                     "after a moment with a note that others may not see it.")
        ->addKeywords({"own", "sent", "missing", "disappear", "fast", "send"})
        ->addTo(layout);
    layout.addTitle("Streams in splits");
    SettingWidget::checkbox("Block ads on Twitch streams",
                            getSettings()->satorinoPlayerBlockAds)
        ->setTooltip("Loads streams through the proxy below. Ads that still "
                     "come through are muted and covered.")
        ->addKeywords({"ad", "ads", "adblock", "player", "watch", "video"})
        ->addTo(layout);
    std::vector<std::pair<QString, QVariant>> proxies;
    proxies.emplace_back("None", "");
    for (const auto &preset : playerProxyPresets())
    {
        proxies.emplace_back(preset.name, preset.address);
    }
    proxies.emplace_back("Your own", PLAYER_PROXY_CUSTOM);
    SettingWidget::dropdown("Proxy", getSettings()->satorinoPlayerProxyChoice,
                            proxies)
        ->setTooltip("Luminous is a free server run by volunteers, so it can "
                     "be down or still show ads.\n\n"
                     "It sees your IP address and which channel you watch, "
                     "but never your login. The video doesn't go through "
                     "it. Without a login, subscriptions don't count, so "
                     "use None for channels you're subscribed to.\n\n"
                     "The player shows \"(proxy)\" while it's used. If it "
                     "can't be reached, streams load without it.")
        ->addKeywords({"ad", "ads", "adblock", "player", "proxy", "ttv lol"})
        ->conditionallyEnabledBy(getSettings()->satorinoPlayerBlockAds)
        ->addTo(layout);
    SettingWidget::lineEdit("Your own proxy",
                            getSettings()->satorinoPlayerProxy,
                            "https://playlist-server or http://host:port")
        ->setTooltip("Used if \"Your own\" is chosen above. It has to be in a "
                     "country where Twitch shows no ads.\n\n"
                     "https://host: playlist servers like the ones for TTV LOL "
                     "PRO v1. They don't get your login.\n"
                     "http://user:password@host:port or socks5://host:port: "
                     "regular proxies.")
        ->addKeywords({"ad", "ads", "adblock", "player", "proxy", "socks"})
        ->conditionallyEnabledBy(getSettings()->satorinoPlayerProxyChoice,
                                 PLAYER_PROXY_CUSTOM)
        ->addTo(layout);
    layout.addTitle("Badges of single users");
    layout.addDescription(
        "Hide badges on certain people and keep them on everybody else.");
    SettingWidget::checkbox("Hide badges of the users in my list",
                            getSettings()->satorinoHiddenBadgesEnabled)
        ->setTooltip("When off, everybody's badges show again. Your list "
                     "stays saved.")
        ->addKeywords({"badge", "hide", "remove", "user", "username"})
        ->addTo(layout);
    layout.addButton("Choose users and badges...", [this] {
        auto *dialog = new HiddenBadgesDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });
    layout.addTitle("Mentions tabs");
    layout.addDescription(
        "Collect badge, phrase, user, filter and other highlights in their own "
        "splits instead of /mentions. Open one from the channel picker, under "
        "Mentions.");
    SettingWidget::checkbox("Enable custom mentions tabs",
                            getSettings()->satorinoMentionTabsEnabled)
        ->setTooltip("When off, every highlight goes to /mentions again.")
        ->addKeywords({"mentions", "highlights", "badge", "filter", "tab"})
        ->addTo(layout);
    SettingWidget::checkbox("Only keep mentions of you in /mentions",
                            getSettings()->satorinoMentionsOnlyUser)
        ->conditionallyEnabledBy(getSettings()->satorinoMentionTabsEnabled)
        ->setTooltip("Once you have a custom tab, /mentions only shows your "
                     "username and replies to you. Highlights that aren't in "
                     "any tab still show in chat. When off, those go to "
                     "/mentions as well.")
        ->addKeywords({"mentions", "highlights", "ping"})
        ->addTo(layout);
    layout.addButton("Manage mentions tabs...", [this] {
        auto *dialog = new MentionTabsDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });

    layout.addTitle("Channel point redeems");
    const QStringList keywords{"channel points", "rewards", "redeems",
                               "Twitch"};
    SettingWidget::checkbox("Show disabled redeems",
                            getSettings()->satorinoRedeemsShowDisabled)
        ->addKeywords(keywords)
        ->addTo(layout);
    SettingWidget::checkbox("Show paused redeems",
                            getSettings()->satorinoRedeemsShowPaused)
        ->addKeywords(keywords)
        ->addTo(layout);
    SettingWidget::checkbox("Show redeems only available during a stream when "
                            "the channel is offline",
                            getSettings()->satorinoRedeemsShowOfflineStream)
        ->setTooltip(
            "Include unavailable or cached rewards while offline. The existing "
            "Twitch data does not distinguish stream-only rewards from other "
            "offline unavailability. Cached rewards cannot be redeemed.")
        ->addKeywords(keywords)
        ->addKeywords({"live", "offline", "stream"})
        ->addTo(layout);
    SettingWidget::checkbox("Hide redeems on cooldown",
                            getSettings()->satorinoRedeemsHideCooldown)
        ->setTooltip("Hide live rewards reported as out of stock. The existing "
                     "Twitch data does not distinguish cooldown from other "
                     "stock limits or provide a remaining time.")
        ->addKeywords(keywords)
        ->addKeywords({"cooldown", "stock"})
        ->addTo(layout);
    SettingWidget::checkbox("Enable pinning redeems",
                            getSettings()->satorinoRedeemsEnablePinning)
        ->setTooltip("Select a reward to pin it using the small button inside "
                     "its preview. Turning pinning off keeps your saved pins.")
        ->addKeywords(keywords)
        ->addKeywords({"pin", "pinning"})
        ->addTo(layout);
    SettingWidget::checkbox("Enable auto redeem",
                            getSettings()->satorinoRedeemsEnableAuto)
        ->setTooltip("Select a reward and click the star next to its pin to "
                     "redeem it as soon as it's available. Rewards without a "
                     "cooldown are redeemed once. This spends your channel "
                     "points without asking again, while the channel is open.")
        ->addKeywords(keywords)
        ->addKeywords({"auto", "automatic", "star"})
        ->addTo(layout);
    // satorino: opt-in outgoing raid tabs, with one dependent switch option.
    layout.addTitle("Raids");
    SettingWidget::checkbox("Open a tab for the channel being raided",
                            getSettings()->satorinoRaidsOpenTab)
        ->setTooltip("Follow outgoing raids from open Twitch channels using "
                     "the shared raid status feed, even when the raid bar is "
                     "hidden. Only opens chat; never sends a message.")
        ->addKeywords({"raid", "Twitch", "tab"})
        ->addTo(layout);
    SettingWidget::checkbox("Switch to the new tab",
                            getSettings()->satorinoRaidsSwitchTab)
        ->conditionallyEnabledBy(getSettings()->satorinoRaidsOpenTab)
        ->setTooltip(
            "Selects the target unless the current input has an unsent draft. "
            "While another app is active, selects silently without raising or "
            "focusing satorino.")
        ->addKeywords({"raid", "focus", "tab"})
        ->addTo(layout);
    // satorino: one calm text line; tooltip contains the full per-watch states.
    this->raidStatus_ = layout.addDescription("Raid watch: initializing");
    this->raidStatus_->setTextFormat(Qt::PlainText);
    this->raidStatus_->setOpenExternalLinks(false);
    this->raidStatus_->setWordWrap(false);
    this->raidStatus_->setSizePolicy(QSizePolicy::Ignored,
                                     QSizePolicy::Preferred);
    this->raidStatus_->setMinimumWidth(0);
    auto palette = this->raidStatus_->palette();
    palette.setColor(QPalette::WindowText, QColor("#888888"));
    this->raidStatus_->setPalette(palette);
    this->addLocalFlags(layout);
    this->addLiveStatus(layout);
    layout.addStretch();
}

void SatorinoPage::addEmotePriority(GeneralPageView &layout)
{
    layout.addTitle("Emote priority");
    layout.addDescription(
        "When providers share an emote name, the highest provider with that "
        "emote wins in new chat messages.");

    auto &setting = getSettings()->satorinoEmotePriority;
    auto *group = new QWidget;
    auto *rowsLayout = new QVBoxLayout(group);
    rowsLayout->setContentsMargins(0, 0, 0, 0);
    rowsLayout->setSpacing(0);

    struct ProviderRow {
        QLabel *name;
        QPushButton *up;
        QPushButton *down;
    };
    std::array<ProviderRow, DEFAULT_EMOTE_PRIORITY.size()> rows{};
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        auto *row = new QWidget(group);
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(2, 4, 2, 4);
        line->setSpacing(4);
        auto &controls = rows[i];
        controls.name = new QLabel(row);
        controls.up = new QPushButton(QStringLiteral("↑"), row);
        controls.down = new QPushButton(QStringLiteral("↓"), row);
        line->addWidget(controls.name, 1);
        line->addWidget(controls.up);
        line->addWidget(controls.down);
        controls.up->setFixedWidth(26);
        controls.down->setFixedWidth(26);
        controls.up->setEnabled(i > 0);
        controls.down->setEnabled(i + 1 < rows.size());
        rowsLayout->addWidget(row);

        const auto move = [&setting, i](std::size_t target) {
            auto order = parseEmotePriority(setting.getValue());
            if (target >= order.size())
            {
                return;
            }
            std::swap(order[i], order[target]);
            QStringList saved;
            for (const auto provider : order)
            {
                saved.append(emoteProviderName(provider).toString());
            }
            setting.setValue(saved);
        };
        if (i > 0)
        {
            QObject::connect(controls.up, &QPushButton::clicked, row,
                             [move, i] {
                                 move(i - 1);
                             });
        }
        if (i + 1 < rows.size())
        {
            QObject::connect(controls.down, &QPushButton::clicked, row,
                             [move, i] {
                                 move(i + 1);
                             });
        }
    }

    auto *reset = new QPushButton("Reset order", group);
    rowsLayout->addWidget(reset, 0, Qt::AlignRight);
    QObject::connect(reset, &QPushButton::clicked, group, [&setting] {
        setting.setValue(QStringList{});
    });

    setting.connect(
        [rows, reset](const QStringList &saved) {
            const auto order = parseEmotePriority(saved);
            for (std::size_t i = 0; i < rows.size(); ++i)
            {
                const auto name = emoteProviderName(order[i]).toString();
                const auto &controls = rows[i];
                controls.name->setText(name);
                controls.up->setToolTip(QStringLiteral("Move %1 up").arg(name));
                controls.down->setToolTip(
                    QStringLiteral("Move %1 down").arg(name));
                controls.up->setAccessibleName(controls.up->toolTip());
                controls.down->setAccessibleName(controls.down->toolTip());
            }
            reset->setEnabled(order != DEFAULT_EMOTE_PRIORITY);
        },
        this->managedConnections_);

    layout.addWidget(
        group, {"Emote priority", "Twitch", "7TV", "FFZ", "BTTV", "cyex.tv"});
}

// satorino: snapshots are cheap and update only while this page is visible.
void SatorinoPage::showEvent(QShowEvent *event)
{
    SettingsPage::showEvent(event);
    this->refreshRaidStatus();
    this->raidStatusTimer_.start();
}
void SatorinoPage::hideEvent(QHideEvent *event)
{
    this->raidStatusTimer_.stop();
    SettingsPage::hideEvent(event);
}
void SatorinoPage::refreshRaidStatus()
{
    if (!this->raidStatus_ || !this->isVisible())
        return;
    this->raidStatus_->setText(getApp()->getWindows()->satorinoRaidStatus());
    this->raidStatus_->setToolTip(
        getApp()->getWindows()->satorinoRaidDetails());
}
}  // namespace chatterino

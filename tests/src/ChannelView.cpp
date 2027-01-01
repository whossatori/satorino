// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/ChannelView.hpp"

#include "common/Channel.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/CommandController.hpp"
#include "messages/layouts/MessageLayout.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/Logging.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/WindowManager.hpp"
#include "Test.hpp"
#include "widgets/buttons/LabelButton.hpp"
#include "widgets/Scrollbar.hpp"

#include <QApplication>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>

#include <algorithm>
#include <memory>
#include <vector>

using namespace chatterino;

namespace {

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : windowManager(this->args, this->paths_, this->settings, this->theme,
                        this->fonts)
        , commands(this->paths_)
    {
    }

    WindowManager *getWindows() override
    {
        return &this->windowManager;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    CommandController *getCommands() override
    {
        return &this->commands;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    ILogging *getChatLogger() override
    {
        return &this->logging;
    }

    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    AccountController accounts;
    mock::MockTwitchIrcServer twitch;
    mock::EmptyLogging logging;
    mock::EmoteController emotes;
    WindowManager windowManager;
    CommandController commands;
};

QStringList actionTexts(const QMenu *menu)
{
    QStringList texts;
    for (const auto *action : menu->actions())
    {
        if (!action->isSeparator())
        {
            texts.append(action->text().remove('&'));
        }
    }
    return texts;
}

QMenu *findSubmenu(const QMenu *menu, const QString &text)
{
    for (const auto *action : menu->actions())
    {
        if (action->text().remove('&') == text)
        {
            return action->menu();
        }
    }
    return nullptr;
}

/// Right-clicks the first message and returns the menu that opens.
QMenu *openMessageMenu(ChannelView &view)
{
    const QPointF pos(5, 5);
    const auto globalPos = view.mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, pos, globalPos, Qt::RightButton,
                      Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, globalPos,
                        Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &release);

    return view.findChild<QMenu *>(Qt::FindDirectChildrenOnly);
}

}  // namespace

TEST(ChannelViewTest, GoToBottomGeometryUpdatesWhenScaleChanges)
{
    MockApplication mockApplication;

    ChannelView view(nullptr);
    view.resize(320, 180);

    const auto widgets = view.findChildren<QWidget *>();
    const auto it =
        std::find_if(widgets.begin(), widgets.end(), [](QWidget *w) {
            return dynamic_cast<LabelButton *>(w) != nullptr;
        });
    auto *button =
        it == widgets.end() ? nullptr : dynamic_cast<LabelButton *>(*it);
    ASSERT_NE(button, nullptr);

    auto *scrollbar = view.scrollbar();
    ASSERT_NE(scrollbar, nullptr);

    auto *label = button->findChild<QLabel *>();
    ASSERT_NE(label, nullptr);

    const auto initialHeight = button->height();
    const auto initialScrollbarWidth = scrollbar->width();
    const auto initialLabelFontHeight = label->fontMetrics().height();

    view.setOverrideScale(1.5F);

    EXPECT_GT(button->height(), initialHeight);
    EXPECT_GT(scrollbar->width(), initialScrollbarWidth);
    EXPECT_GT(label->fontMetrics().height(), initialLabelFontHeight);
    EXPECT_EQ(label->font(), button->font());
    EXPECT_EQ(button->height(), int(view.scale() * 26));
    EXPECT_EQ(button->geometry().bottom(), view.rect().bottom());
    EXPECT_EQ(scrollbar->width(), int(view.scale() * 16));
}

TEST(ChannelViewTest, ReusesSnapshotAndRefreshesAfterPause)
{
    MockApplication mockApplication;
    ChannelView view(nullptr);
    view.setChannel(std::make_shared<Channel>("test", Channel::Type::None));
    view.setPausable(true);

    const auto channel = view.channel();
    const auto first = makeSystemMessage("first");
    channel->addMessage(first, MessageContext::Repost);
    const auto &snapshot = view.getMessagesSnapshot();
    ASSERT_EQ(snapshot.size(), 1);
    EXPECT_EQ(snapshot.front()->getMessagePtr(), first);
    const auto *storage = &snapshot.front();
    EXPECT_EQ(&view.getMessagesSnapshot().front(), storage);

    view.pause(PauseReason::Mouse);
    const auto second = makeSystemMessage("second");
    channel->addMessage(second, MessageContext::Repost);
    const auto replacement = makeSystemMessage("replacement");
    channel->replaceMessage(size_t{0}, replacement);
    ASSERT_EQ(view.getMessagesSnapshot().size(), 1);
    EXPECT_EQ(snapshot.front()->getMessagePtr(), first);

    view.unpause(PauseReason::Mouse);
    ASSERT_EQ(view.getMessagesSnapshot().size(), 2);
    EXPECT_EQ(snapshot.front()->getMessagePtr(), replacement);
    EXPECT_EQ(snapshot.back()->getMessagePtr(), second);

    view.clearMessages();
    EXPECT_TRUE(view.getMessagesSnapshot().empty());
}

// satorino: new messages are added to the snapshot without copying the others
TEST(ChannelViewTest, SnapshotFollowsNewMessages)
{
    MockApplication mockApplication;
    constexpr size_t limit = 100;
    ChannelView view(nullptr, ChannelView::Context::None, limit);
    view.setChannel(std::make_shared<Channel>("test", Channel::Type::None));
    view.setPausable(true);

    std::vector<MessagePtr> expected;
    const auto add = [&](const QString &text) {
        const auto message = makeSystemMessage(text);
        view.channel()->addMessage(message, MessageContext::Repost);
        expected.push_back(message);
        if (expected.size() > limit)
        {
            expected.erase(expected.begin());
        }
    };
    const auto shown = [&] {
        std::vector<MessagePtr> messages;
        for (const auto &layout : view.getMessagesSnapshot())
        {
            messages.push_back(layout->getMessagePtr());
        }
        return messages;
    };

    for (size_t i = 0; i < limit * 2; i++)
    {
        add(QString::number(i));
        ASSERT_EQ(shown(), expected);
    }

    const auto before = expected;
    view.pause(PauseReason::Mouse);
    add("while paused");
    EXPECT_EQ(shown(), before);
    view.unpause(PauseReason::Mouse);
    EXPECT_EQ(shown(), expected);

    add("after");
    EXPECT_EQ(shown(), expected);
}

TEST(ChannelViewTest, PinMenu)
{
    MockApplication app;

    // the broadcaster has mod rights
    auto channel = std::make_shared<TwitchChannel>(
        app.accounts.twitch.getCurrent()->getUserName());
    ASSERT_TRUE(channel->hasModRights());

    MessageBuilder builder;
    builder->id = "message-1";
    builder.emplace<TextElement>("hello", MessageElementFlag::Text);
    channel->addMessage(builder.release(), MessageContext::Original);

    ChannelView view(nullptr);
    view.resize(320, 180);
    view.setChannel(channel);
    view.show();

    const QStringList durations{
        "Until stream ends", "1 minute",   "5 minutes",
        "10 minutes",        "20 minutes", "30 minutes",
    };

    std::unique_ptr<QMenu> menu(openMessageMenu(view));
    ASSERT_NE(menu, nullptr);
    EXPECT_TRUE(actionTexts(menu.get()).contains("Pin message"));
    auto *pinFor = findSubmenu(menu.get(), "Pin for");
    ASSERT_NE(pinFor, nullptr);
    EXPECT_EQ(actionTexts(pinFor), durations);

    app.settings.movePinToModerateMenu = true;
    menu.reset();
    menu.reset(openMessageMenu(view));
    ASSERT_NE(menu, nullptr);
    EXPECT_FALSE(actionTexts(menu.get()).contains("Pin message"));
    EXPECT_EQ(findSubmenu(menu.get(), "Pin for"), nullptr);
    auto *moderate = findSubmenu(menu.get(), "Moderate");
    ASSERT_NE(moderate, nullptr);
    EXPECT_EQ(actionTexts(moderate),
              (QStringList{"Pin message", "Pin for", "Delete message"}));

    TwitchChannel::PinnedMessage pin;
    pin.messageId = "message-1";
    channel->setPinnedMessage(pin);
    menu.reset();
    menu.reset(openMessageMenu(view));
    ASSERT_NE(menu, nullptr);
    moderate = findSubmenu(menu.get(), "Moderate");
    ASSERT_NE(moderate, nullptr);
    EXPECT_EQ(actionTexts(moderate),
              (QStringList{"Unpin message", "Delete message"}));
}

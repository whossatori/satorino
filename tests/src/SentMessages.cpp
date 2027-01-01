// SPDX-FileCopyrightText: 2027 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/SentMessages.hpp"

#include "messages/Message.hpp"

#include <gtest/gtest.h>

using namespace chatterino;
using namespace chatterino::satorino;
using namespace std::chrono_literals;

namespace {

const SentMessage::TimePoint START{1h};

}  // namespace

TEST(SentMessages, NothingIsShownIfTheMessageComesBack)
{
    SentMessages messages;
    messages.sent("forsen", "hello", START);
    messages.accepted("forsen", {{"id", "1"}}, START + 100ms);
    EXPECT_EQ(messages.received("forsen", "1", "hello"), nullptr);
    EXPECT_FALSE(messages.isWaiting());
    EXPECT_TRUE(messages.takeOverdue(START + 1min).notSeen.empty());
}

TEST(SentMessages, AcceptedButLost)
{
    SentMessages messages;
    messages.sent("forsen", "/me hello", START);
    messages.accepted("forsen", {{"color", "#FF0000"}}, START + 100ms);
    EXPECT_TRUE(messages.takeOverdue(START + 1500ms).notSeen.empty());

    const auto overdue = messages.takeOverdue(START + 1600ms);
    ASSERT_EQ(overdue.notSeen.size(), 1);
    EXPECT_EQ(overdue.notSeen[0].text, "hello");
    EXPECT_TRUE(overdue.notSeen[0].isAction);
    EXPECT_EQ(overdue.notSeen[0].tags.value("color"), "#FF0000");
    EXPECT_FALSE(messages.isWaiting());
}

TEST(SentMessages, LateMessageReplacesItsCopyOnce)
{
    SentMessages messages;
    messages.sent("forsen", "hello", START);
    messages.accepted("forsen", {{"id", "1"}}, START);
    auto overdue = messages.takeOverdue(START + 2s);
    ASSERT_EQ(overdue.notSeen.size(), 1);

    const MessagePtr copy = std::make_shared<Message>();
    messages.shown(std::move(overdue.notSeen[0]), copy);
    EXPECT_EQ(messages.received("nymn", "1", "hello"), nullptr);
    EXPECT_EQ(messages.received("forsen", "1", "hello"), copy);
    EXPECT_EQ(messages.received("forsen", "1", "hello"), nullptr);
}

TEST(SentMessages, SameTextAgainDoesNotReplaceTheLostOne)
{
    SentMessages messages;
    messages.sent("forsen", "W", START);
    messages.accepted("forsen", {}, START);
    auto overdue = messages.takeOverdue(START + 2s);
    ASSERT_EQ(overdue.notSeen.size(), 1);
    messages.shown(std::move(overdue.notSeen[0]), std::make_shared<Message>());

    messages.sent("forsen", "W", START + 3s);
    EXPECT_EQ(messages.received("forsen", "2", "W"), nullptr);
    EXPECT_FALSE(messages.isWaiting());
}

TEST(SentMessages, OnlyTheLostOneOfTwoIsOverdue)
{
    SentMessages messages;
    messages.sent("forsen", "first", START);
    messages.sent("forsen", "second", START + 100ms);
    messages.accepted("forsen", {}, START + 100ms);
    messages.accepted("forsen", {}, START + 200ms);
    // Replies come back with a mention
    EXPECT_EQ(messages.received("forsen", "", "@user second"), nullptr);

    const auto overdue = messages.takeOverdue(START + 2s);
    ASSERT_EQ(overdue.notSeen.size(), 1);
    EXPECT_EQ(overdue.notSeen[0].text, "first");
}

TEST(SentMessages, RefusedMessagesAreForgotten)
{
    SentMessages messages;
    messages.sent("forsen", "without answer", START);
    messages.refused("forsen");
    EXPECT_FALSE(messages.isWaiting());

    messages.sent("forsen", "with both answers", START);
    messages.accepted("forsen", {}, START);
    messages.refused("forsen");
    EXPECT_FALSE(messages.isWaiting());
}

TEST(SentMessages, NoAnswer)
{
    SentMessages messages;
    messages.sent("forsen", "hello", START);
    EXPECT_TRUE(messages.takeOverdue(START + 9s).notAnswered.empty());
    EXPECT_EQ(messages.takeOverdue(START + 10s).notAnswered.size(), 1);
    EXPECT_FALSE(messages.isWaiting());
}

TEST(SentMessages, CommandsAreNotTracked)
{
    SentMessages messages;
    messages.sent("forsen", "/color red", START);
    messages.sent("forsen", ".color red", START);
    EXPECT_FALSE(messages.isWaiting());
}

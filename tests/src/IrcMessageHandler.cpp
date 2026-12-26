// SPDX-FileCopyrightText: 2022 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/twitch/IrcMessageHandler.hpp"

#include "common/Env.hpp"
#include "common/Literals.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/highlights/HighlightController.hpp"
#include "controllers/highlights/types/AnyHighlight.hpp"
#include "controllers/ignores/IgnorePhrase.hpp"
#include "controllers/sound/NullBackend.hpp"
#include "lib/Snapshot.hpp"
#include "messages/Emote.hpp"
#include "messages/Message.hpp"
#include "messages/MessageElement.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/ChatterinoBadges.hpp"
#include "mocks/DisabledStreamerMode.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/Helix.hpp"
#include "mocks/LinkResolver.hpp"
#include "mocks/Logging.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "mocks/UserData.hpp"
#include "providers/bttv/BttvBadges.hpp"
#include "providers/chatsen/ChatsenBadges.hpp"
#include "providers/dankchat/DankChatBadges.hpp"
#include "providers/ffz/FfzBadges.hpp"
#include "providers/ffzap/FfzApBadges.hpp"
#include "providers/folhinha/FolhinhaBadges.hpp"
#include "providers/homies/HomiesBadges.hpp"
#include "providers/seventv/SeventvBadges.hpp"
#include "providers/seventv/SeventvPersonalEmotes.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/ChannelPointReward.hpp"
#include "providers/twitch/PubSubManager.hpp"
#include "providers/twitch/SatorinoPinnedEmotes.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchBadge.hpp"
#include "providers/twitch/TwitchBadges.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Settings.hpp"
#include "Test.hpp"
#include "util/IrcHelpers.hpp"
#include "util/VectorMessageSink.hpp"

#include <IrcConnection>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringBuilder>

#include <unordered_map>
#include <vector>

using namespace chatterino;
using namespace literals;

namespace {

/// Controls whether snapshots will be updated (true) or verified (false)
///
/// In CI, all snapshots must be verified, thus the integrity tests checks for
/// this constant.
///
/// When adding a test, start with `{ "input": "..." }` and set this to `true`
/// to generate an initial snapshot. Make sure to verify the output!
const bool UPDATE_SNAPSHOTS =
    chatterino::env::readBool("CHATTERINO_UPDATE_TEST_SNAPSHOTS", false);

const QString IRC_CATEGORY = u"IrcMessageHandler"_s;

class MockApplication : public mock::BaseApplication
{
public:
    MockApplication()
        : MockApplication(QString{})
    {
    }

    MockApplication(const QString &settingsData)
        : mock::BaseApplication(settingsData, /*runMigrations*/ true)
        , highlights(this->settings, &this->accounts)
    {
    }

    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    IUserDataController *getUserData() override
    {
        return &this->userData;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    IChatterinoBadges *getChatterinoBadges() override
    {
        return &this->chatterinoBadges;
    }

    FfzBadges *getFfzBadges() override
    {
        return &this->ffzBadges;
    }

    BttvBadges *getBttvBadges() override
    {
        return &this->bttvBadges;
    }

    SeventvBadges *getSeventvBadges() override
    {
        return &this->seventvBadges;
    }

    FolhinhaBadges *getFolhinhaBadges() override
    {
        return &this->folhinhaBadges;
    }

    HomiesBadges *getHomiesBadges() override
    {
        return &this->homiesBadges;
    }

    HighlightController *getHighlights() override
    {
        return &this->highlights;
    }

    SeventvPersonalEmotes *getSeventvPersonalEmotes() override
    {
        return &this->personalEmotes;
    }

    BttvEmotes *getBttvEmotes() override
    {
        return &this->bttvEmotes;
    }

    FfzEmotes *getFfzEmotes() override
    {
        return &this->ffzEmotes;
    }

    SeventvEmotes *getSeventvEmotes() override
    {
        return &this->seventvEmotes;
    }

    ILogging *getChatLogger() override
    {
        return &this->logging;
    }

    TwitchBadges *getTwitchBadges() override
    {
        return &this->twitchBadges;
    }

    ILinkResolver *getLinkResolver() override
    {
        return &this->linkResolver;
    }

    ISoundController *getSound() override
    {
        return &this->sound;
    }

    PubSub *getTwitchPubSub() override
    {
        return &this->pubSub;
    }

    FfzApBadges *getFfzApBadges() override
    {
        return &this->ffzApBadges;
    }

    DankChatBadges *getDankChatBadges() override
    {
        return &this->dankChatBadges;
    }

    ChatsenBadges *getChatsenBadges() override
    {
        return &this->chatsenBadges;
    }

    mock::EmptyLogging logging;
    AccountController accounts;
    mock::EmoteController emotes;
    mock::Helix helix;
    mock::UserDataController userData;
    mock::MockTwitchIrcServer twitch;
    mock::ChatterinoBadges chatterinoBadges;
    FfzBadges ffzBadges;
    BttvBadges bttvBadges;
    SeventvBadges seventvBadges;
    FolhinhaBadges folhinhaBadges;
    HomiesBadges homiesBadges;
    HighlightController highlights;
    SeventvPersonalEmotes personalEmotes;
    BttvEmotes bttvEmotes;
    FfzEmotes ffzEmotes;
    SeventvEmotes seventvEmotes;
    TwitchBadges twitchBadges;
    mock::EmptyLinkResolver linkResolver;
    NullBackend sound;
    PubSub pubSub{u"wss://127.0.0.1:9050"_s};
    FfzApBadges ffzApBadges;
    DankChatBadges dankChatBadges;
    ChatsenBadges chatsenBadges;
};

std::pair<const EmoteName, EmotePtr> makeEmote(Emote &&emote)
{
    auto ptr = std::make_shared<Emote>(std::move(emote));
    ptr->homePage = {u"https://chatterino.com/" % ptr->name.string};
    ptr->tooltip = {ptr->name.string % u" Tooltip"_s};
    ptr->author = {u"Chatterino"_s};
    ptr->images = {
        Url{u"https://chatterino.com/" % ptr->name.string % u".png"}};
    return {ptr->name, ptr};
}

using EmoteMapPtr = std::shared_ptr<const EmoteMap>;

EmoteMapPtr makeEmotes(auto &&...emotes)
{
    auto map = std::make_shared<EmoteMap>();
    ((map->emplace(makeEmote(std::forward<decltype(emotes)>(emotes)))), ...);
    return map;
}

QT_WARNING_PUSH
QT_WARNING_DISABLE_CLANG("-Wmissing-field-initializers")

struct MockEmotes {
    EmoteMapPtr seventv;
    EmoteMapPtr bttv;
    EmoteMapPtr ffz;
    EmoteMapPtr twitchAccount;

    static MockEmotes channel()
    {
        return {
            .seventv = makeEmotes(
                Emote{
                    .name = {u"7TVEmote"_s},
                    .id = {u"1"_s},
                },
                Emote{
                    .name = {u"7TVEmote0w"_s},
                    .zeroWidth = true,
                    .id = {u"2"_s},
                    .baseName = EmoteName{u"ZeroWidth"_s},
                },
                Emote{
                    .name = {u"PogChamp"_s},
                    .id = {u"3"_s},
                }),
            .bttv = makeEmotes(
                Emote{
                    .name = {u"BTTVEmote"_s},
                },
                Emote{
                    .name = {u"Kappa"_s},
                }),
            .ffz = makeEmotes(
                Emote{
                    .name = {u"FFZEmote"_s},
                },
                Emote{
                    .name = {u"Keepo"_s},
                }),
        };
    }

    static MockEmotes twitchdev()
    {
        return {
            .seventv = makeEmotes(Emote{
                .name = {u"7TVTwitchDev"_s},
                .id = {u"t5"_s},
            }),
            .bttv = makeEmotes(Emote{
                .name = {u"BTTVTwitchDev"_s},
            }),
            .ffz = makeEmotes(Emote{
                .name = {u"FFZTwitchDev"_s},
            }),
        };
    }

    static MockEmotes global()
    {
        return {
            .seventv = makeEmotes(Emote{
                .name = {u"7TVGlobal"_s},
                .id = {u"G1"_s},
            }),
            .bttv = makeEmotes(Emote{
                .name = {u"BTTVGlobal"_s},
            }),
            .ffz = makeEmotes(Emote{
                .name = {u"FFZGlobal"_s},
            }),
            .twitchAccount = makeEmotes(Emote{
                .name = {u"MyCoolTwitchEmote"_s},
                .id = {u"5678"_s},
            }),
        };
    }
};

const QByteArray CHEERMOTE_JSON{R"({
    "prefix": "Cheer",
    "tiers": [
    {
        "min_bits": 1,
        "id": "1",
        "color": "#979797",
        "images": {
            "dark": {
                "animated": {
                    "1": "https://chatterino.com/bits/1.gif",
                    "2": "https://chatterino.com/bits/2.gif",
                    "4": "https://chatterino.com/bits/4.gif"
                },
                "static": {
                    "1": "https://chatterino.com/bits/1.png",
                    "2": "https://chatterino.com/bits/2.png",
                    "4": "https://chatterino.com/bits/4.png"
                }
            }
        },
        "can_cheer": true,
        "show_in_bits_card": true
    },
    {
        "min_bits": 100,
        "id": "100",
        "color": "#9c3ee8",
        "images": {
            "dark": {
                "animated": {
                    "1": "https://chatterino.com/bits/1.gif",
                    "2": "https://chatterino.com/bits/2.gif",
                    "4": "https://chatterino.com/bits/4.gif"
                },
                "static": {
                    "1": "https://chatterino.com/bits/1.png",
                    "2": "https://chatterino.com/bits/2.png",
                    "4": "https://chatterino.com/bits/4.png"
                }
            }
        },
        "can_cheer": true,
        "show_in_bits_card": true
    }
    ],
    "type": "global_first_party",
    "order": 1,
    "last_updated": "2018-05-22T00:06:04Z",
    "is_charitable": false
})"_ba};

const QByteArray LOCAL_BADGE_JSON{R"({
    "data": [
        {
            "set_id": "subscriber",
            "versions": [
                {
                "click_url": null,
                "description": "Subscriber",
                "id": "3072",
                "image_url_1x": "https://chatterino.com/tb-1",
                "image_url_2x": "https://chatterino.com/tb-2",
                "image_url_4x": "https://chatterino.com/tb-3",
                "title": "Subscriber"
                }
            ]
        }
    ]
})"_ba};

const QByteArray SETTINGS_DEFAULT{"{}"_ba};

std::shared_ptr<TwitchChannel> makeMockTwitchChannel(
    const QString &name, const testlib::Snapshot &snapshot)
{
    auto chan = std::make_shared<TwitchChannel>(name);
    auto mocks = MockEmotes::channel();
    chan->setSeventvEmotes(std::move(mocks.seventv));
    chan->setBttvEmotes(std::move(mocks.bttv));
    chan->setFfzEmotes(std::move(mocks.ffz));

    QJsonObject defaultImage{
        {u"url_1x"_s, u"https://chatterino.com/reward1x.png"_s},
        {u"url_2x"_s, u"https://chatterino.com/reward2x.png"_s},
        {u"url_4x"_s, u"https://chatterino.com/reward4x.png"_s},
    };
    chan->addKnownChannelPointReward({{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"unused"_s},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"id"_s, u"31a2344e-0fce-4229-9453-fb2e8b6dd02c"_s},
             {u"is_user_input_required"_s, true},
             {u"title"_s, u"my reward"_s},
             {u"image"_s, defaultImage},
         }}},
    }});
    chan->addKnownChannelPointReward({{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"unused"_s},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"id"_s, u"dc8d1dac-256e-42b9-b7ba-40b32e5294e2"_s},
             {u"is_user_input_required"_s, false},
             {u"title"_s, u"test"_s},
             {u"image"_s, defaultImage},
         }}},
    }});
    chan->addKnownChannelPointReward({{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"unused"_s},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"default_bits_cost"_s, 2},
             {u"bits_cost"_s, 0},
             {u"pricing_type"_s, u"BITS"_s},
             {u"reward_type"_s, u"CELEBRATION"_s},
             {u"is_user_input_required"_s, false},
             {u"title"_s, u"BitReward"_s},
             {u"image"_s, defaultImage},
         }}},
        {u"redemption_metadata"_s,
         QJsonObject{
             {u"celebration_emote_metadata"_s,
              QJsonObject{
                  {u"emote"_s,
                   {{
                       {u"id"_s, u"42"_s},
                       {u"token"_s, u"MyBitsEmote"_s},
                   }}},
              }},
         }},
    }});

    chan->addKnownChannelPointReward({{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"unused"_s},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"id"_s, u"ffzge-title"_s},
             {u"is_user_input_required"_s, true},
             {u"title"_s, u"Giant FFZ:GE"_s},
             {u"prompt"_s, u"Send an emote"_s},
             {u"image"_s, defaultImage},
         }}},
    }});
    chan->addKnownChannelPointReward({{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"unused"_s},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"id"_s, u"ffzge-prompt"_s},
             {u"is_user_input_required"_s, true},
             {u"title"_s, u"Giant emote"_s},
             {u"prompt"_s, u"Your last emote gets big FFZ:GE"_s},
             {u"image"_s, defaultImage},
         }}},
    }});
    chan->addKnownChannelPointReward({{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"unused"_s},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"id"_s, u"ffzge-lowercase"_s},
             {u"is_user_input_required"_s, true},
             {u"title"_s, u"Giant ffz:ge"_s},
             {u"prompt"_s, u"lowercase ffz:ge"_s},
             {u"image"_s, defaultImage},
         }}},
    }});

    chan->setUserColor("UserColor", {1, 2, 3, 4});
    chan->setUserColor("UserColor2", {5, 6, 7, 8});
    chan->addRecentChatter("UserChatter");
    chan->addRecentChatter("UserColor");

    chan->setCheerEmoteSets({
        HelixCheermoteSet{QJsonDocument::fromJson(CHEERMOTE_JSON).object()},
    });

    chan->setFfzChannelBadges({{u"123456"_s, {3, 4}}});

    chan->addTwitchBadgeSets(HelixChannelBadges{
        QJsonDocument::fromJson(LOCAL_BADGE_JSON).object(),
    });

    if (snapshot.param("ffzCustomVipBadge").toBool())
    {
        chan->setFfzCustomVipBadge(std::make_shared<Emote>(Emote{
            .name = {},
            .images = {Url{"https://chatterino.com/ffz-vip1x.png"}},
            .tooltip = {"VIP"},
            .homePage = {},
        }));
    }
    if (snapshot.param("ffzCustomModBadge").toBool())
    {
        chan->setFfzCustomModBadge(std::make_shared<Emote>(Emote{
            .name = {},
            .images = {Url{"https://chatterino.com/ffz-mod1x.png"}},
            .tooltip = {"Moderator"},
            .homePage = {},
        }));
    }

    return chan;
}

QT_WARNING_POP

}  // namespace

class TestIrcMessageHandlerP : public ::testing::TestWithParam<QString>
{
public:
    void SetUp() override
    {
        auto param = TestIrcMessageHandlerP::GetParam();
        this->snapshot = testlib::Snapshot::read(IRC_CATEGORY, param);

        this->mockApplication =
            std::make_unique<MockApplication>(QString::fromUtf8(
                this->snapshot->mergedSettings(SETTINGS_DEFAULT)));
        auto mocks = MockEmotes::global();
        this->mockApplication->seventvEmotes.setGlobalEmotes(mocks.seventv);
        this->mockApplication->bttvEmotes.setEmotes(mocks.bttv);
        this->mockApplication->ffzEmotes.setEmotes(mocks.ffz);
        this->mockApplication->getAccounts()->twitch.getCurrent()->setEmotes(
            mocks.twitchAccount);
        this->mockApplication->getUserData()->setUserColor(u"117691339"_s,
                                                           u"#DAA521"_s);

        this->mockApplication->getAccounts()
            ->twitch.getCurrent()
            ->blockUserLocally(u"12345"_s, u"blocked"_s);

        auto makeBadge = [](QStringView platform, QStringView name) {
            return std::make_shared<Emote>(Emote{
                .name = {platform.toString().toLower() % ':' % name},
                .images = {Url{u"https://chatterino.com/" % name % u".png"}},
                .tooltip = {name % u" badge"},
                .homePage = {},
                .zeroWidth = false,
                .id = {},
                .author = {},
                .baseName = {},
            });
        };

        // Chatterino
        this->mockApplication->chatterinoBadges.setBadge(
            {u"123456"_s}, makeBadge(u"chatterino", u"Chatterino"));

        // FrankerFaceZ
        this->mockApplication->ffzBadges.registerBadge(
            1, {.emote = makeBadge(u"frankerfacez", u"FFZ1"),
                .color = {9, 10, 11, 12}});
        this->mockApplication->ffzBadges.registerBadge(
            2, {.emote = makeBadge(u"frankerfacez", u"FFZ2"),
                .color = {13, 14, 15, 16}});
        this->mockApplication->ffzBadges.registerBadge(
            3, {.emote = makeBadge(u"frankerfacez", u"FFZ2"),
                .color = {17, 18, 19, 20}});
        this->mockApplication->ffzBadges.registerBadge(
            4, {.emote = makeBadge(u"frankerfacez", u"FFZ2"),
                .color = {21, 22, 23, 24}});
        this->mockApplication->getFfzBadges()->assignBadgeToUser({u"123456"_s},
                                                                 1);
        this->mockApplication->getFfzBadges()->assignBadgeToUser({u"123456"_s},
                                                                 2);

        // 7TV
        this->mockApplication->getSeventvBadges()->registerBadge({
            {u"id"_s, u"1"_s},
            {u"name"_s, u"7TV badge name"_s},
            {u"tooltip"_s, u"7TV badge"_s},
            {
                u"host"_s,
                {{
                    {u"url"_s, u"//chatterino.com/7tv/"_s},
                    {u"files"_s,
                     QJsonArray{
                         {{
                             {u"name"_s, u"1x"_s},
                             {u"format"_s, u"WEBP"_s},
                             {u"width"_s, 16},
                         }},
                     }},
                }},
            },
        });
        this->mockApplication->getSeventvBadges()->assignBadgeToUser(
            u"1"_s, {u"123456"_s});

        // BetterTTV
        this->mockApplication->getBttvBadges()->registerBadge({
            {u"startedAt"_s, u"2017-01-11T09:54:10.000Z"_s},
            {u"url"_s, u"https://chatterino.com/betterttv/test.png"_s},
        });
        this->mockApplication->getBttvBadges()->assignBadgeToUser(
            u"https://chatterino.com/betterttv/test.png"_s, {u"123456"_s});

        // Twitch
        this->mockApplication->getTwitchBadges()->loadLocalBadges();

        this->twitchdevChannel = std::make_shared<TwitchChannel>("twitchdev");
        this->twitchdevChannel->setRoomId("141981764");

        auto tdMocks = MockEmotes::twitchdev();
        this->twitchdevChannel->setSeventvEmotes(std::move(tdMocks.seventv));
        this->twitchdevChannel->setBttvEmotes(std::move(tdMocks.bttv));
        this->twitchdevChannel->setFfzEmotes(std::move(tdMocks.ffz));

        this->mockApplication->twitch.mockChannels.emplace(
            "twitchdev", this->twitchdevChannel);

        const auto helixExpectations =
            this->snapshot->param("helixExpectations").toObject();
        if (!helixExpectations.isEmpty())
        {
            initializeHelix(&this->mockHelix);

            int nCalls =
                helixExpectations.value("getSharedChatSession").toInt();
            if (nCalls > 0)
            {
                EXPECT_CALL(this->mockHelix, getSharedChatSession)
                    .Times(nCalls);
            }
        }
    }

    void TearDown() override
    {
        this->twitchdevChannel.reset();
        this->mockApplication.reset();
        this->snapshot.reset();
    }

    std::shared_ptr<TwitchChannel> twitchdevChannel;
    std::unique_ptr<MockApplication> mockApplication;
    std::unique_ptr<testlib::Snapshot> snapshot;
    testing::StrictMock<mock::Helix> mockHelix;
};

/// This tests the process of parsing IRC messages and emitting `MessagePtr`s.
///
/// Even though it's in the message builder category, this uses
/// `IrcMesssageHandler` to ensure the correct (or: "real") arguments to build
/// messages.
///
/// Tests are contained in `tests/snapshots/IrcMessageHandler`. Fixtures
/// consist of an object with the keys `input`, `output`, `settings` (optional),
/// and `params` (optional).
///
/// `UPDATE_SNAPSHOTS` (top) controls whether the `output` will be generated or
/// checked.
///
/// `params` is an optional object with the following keys:
/// - `prevMessages`: An array of past messages (used for replies)
/// - `findAllUsernames`: A boolean controlling the equally named setting
///   (default: false)
/// - `nAdditional`: Include n additional built messages (from `prevMessages`)
/// - `helixExpectations`: An object with names of Helix API methods that will
///   be called during the test and the expected call count. Name of the method
///   is the key and the number of calls its value.
TEST_P(TestIrcMessageHandlerP, Run)
{
    auto channel = makeMockTwitchChannel(u"pajlada"_s, *snapshot);

    VectorMessageSink sink;

    const auto &userData = snapshot->param("userData").toObject();
    for (auto it = userData.begin(); it != userData.end(); ++it)
    {
        const auto &userID = it.key();
        const auto &data = it.value().toObject();
        if (auto color = data.value("color").toString(); !color.isEmpty())
        {
            this->mockApplication->getUserData()->setUserColor(userID, color);
        }
    }

    for (auto prevInput : snapshot->param("prevMessages").toArray())
    {
        auto *ircMessage = Communi::IrcMessage::fromData(
            prevInput.toString().toUtf8(), nullptr);
        ASSERT_NE(ircMessage, nullptr);
        IrcMessageHandler::parseMessageInto(ircMessage, sink, channel.get());
        delete ircMessage;
    }

    auto *ircMessage =
        Communi::IrcMessage::fromData(snapshot->inputUtf8(), nullptr);
    ASSERT_NE(ircMessage, nullptr);

    auto nAdditionalMessages = snapshot->param("nAdditional").toInt(0);
    ASSERT_GE(sink.messages().size(), nAdditionalMessages);

    auto firstAddedMsg = sink.messages().size() - nAdditionalMessages;
    IrcMessageHandler::parseMessageInto(ircMessage, sink, channel.get());

    QJsonArray got;
    for (auto i = firstAddedMsg; i < sink.messages().size(); i++)
    {
        got.append(sink.messages()[i]->toJson());
    }

    delete ircMessage;

    ASSERT_TRUE(snapshot->run(got, UPDATE_SNAPSHOTS))
        << "Snapshot " << snapshot->name() << " failed. Expected JSON to be\n"
        << QJsonDocument(snapshot->output().toArray()).toJson() << "\nbut got\n"
        << QJsonDocument(got).toJson() << "\ninstead.";
}

INSTANTIATE_TEST_SUITE_P(
    IrcMessage, TestIrcMessageHandlerP,
    testing::ValuesIn(testlib::Snapshot::discover(IRC_CATEGORY)));

TEST(TestIrcMessageHandlerP, Integrity)
{
    ASSERT_FALSE(UPDATE_SNAPSHOTS);  // make sure fixtures are actually tested
}

TEST(IrcMessageHandler, RecentMessagesDoNotUpdateCurrentUserState)
{
    MockApplication app(QString::fromUtf8(SETTINGS_DEFAULT));
    initializeHelix(&app.helix);
    auto &accounts = app.getAccounts()->twitch;
    accounts.accounts.append(
        std::make_shared<TwitchAccount>("forsenwiki", "", "", "405330073"));
    accounts.load();
    accounts.currentUsername = "forsenwiki";
    ASSERT_EQ(accounts.getCurrent()->getUserId(), "405330073");

    auto channel = std::make_shared<TwitchChannel>("pajlada");
    ASSERT_FALSE(channel->isVip());
    const QByteArray data =
        "@tmi-sent-ts=1790452460376;id=863f60c5-3de6-4ecf-b2ff-20cdd85c12e9;"
        "room-id=11148817;user-id=405330073;display-name=forsenWiki;"
        "badges=vip/1;badge-info=;flags=;user-type=;emotes= "
        ":forsenwiki!forsenwiki@forsenwiki.tmi.twitch.tv "
        "PRIVMSG #pajlada :peepoZ";

    // A message that isn't from a live sink does not set vip status
    auto *historyMessage = Communi::IrcMessage::fromData(data, nullptr);
    ASSERT_NE(historyMessage, nullptr);
    VectorMessageSink historySink({}, MessageFlag::RecentMessage);
    IrcMessageHandler::parseMessageInto(historyMessage, historySink,
                                        channel.get());
    delete historyMessage;
    ASSERT_EQ(historySink.messages().size(), 1);
    EXPECT_FALSE(channel->isVip());

    // The same message parsed from a live sink sets vip status
    auto *liveMessage = Communi::IrcMessage::fromData(data, nullptr);
    ASSERT_NE(liveMessage, nullptr);
    VectorMessageSink liveSink(channel->sinkTraits());
    IrcMessageHandler::parseMessageInto(liveMessage, liveSink, channel.get());
    delete liveMessage;
    ASSERT_EQ(liveSink.messages().size(), 1);
    EXPECT_TRUE(channel->isVip());
}

// satorino: the existing fallback must stay individual on an empty profile.
TEST(IrcMessageHandler, CommunityGiftsDefaultToIndividual)
{
    MockApplication app(QString::fromUtf8(SETTINGS_DEFAULT));
    EXPECT_EQ(getSettings()->satorinoGiftSubsDisplay.getEnum(),
              satorino::GiftSubsDisplay::Individual);
}

TEST(IrcMessageHandler, CommunityGiftRecipientTint)
{
    MockApplication app(QString::fromUtf8(SETTINGS_DEFAULT));
    const QColor tint(80, 50, 140, 110);
    for (bool enabled : {false, true})
    {
        highlights::SubscriptionsHighlight sub;
        sub.enabled = enabled;
        sub.outcome.setBackgroundColor(tint);
        auto &rules = getSettings()->sharedHighlights;
        rules.clear();
        rules.append(sub);
        VectorMessageSink sink;
        auto &batch = sink.communityGiftBatches();
        batch.addSummary("batch", satorino::GiftSubsDisplay::SummaryWithRecipients);
        ASSERT_TRUE(batch.addRecipient("batch", "one", "TestBloom", {}, sink));
        ASSERT_TRUE(batch.addRecipient("batch", "two", "TestLeaf", {}, sink));
        ASSERT_EQ(sink.messages().size(), 1);
        const auto &row = sink.messages().front();
        EXPECT_EQ(row->flags.has(MessageFlag::Highlighted), enabled);
        if (enabled)
        {
            ASSERT_TRUE(row->highlightColor);
            EXPECT_EQ(*row->highlightColor, tint);
        }
    }
}

TEST(IrcMessageHandler, AnonymousGiftMatchPrecedence)
{
    using satorino::GiftSubsDisplay;
    VectorMessageSink sink;
    auto &batch = sink.communityGiftBatches();
    const auto now = QDateTime::fromMSecsSinceEpoch(1700000000000);
    const auto mode = GiftSubsDisplay::SummaryOnly;
    batch.addSummary({}, mode, {}, 2, now);
    batch.addSummary({}, mode, {}, 2, now);
    batch.addSummary("batch", mode, "alias", 2, now);
    EXPECT_TRUE(batch.addRecipient("alias", "one", "TestLeaf", now, sink, true));
    EXPECT_FALSE(batch.addRecipient({}, "two", "TestBud", now, sink, true));
    EXPECT_FALSE(batch.addRecipient({}, "two", "TestBud", now.addSecs(11),
                                    sink, true));
}

TEST(IrcMessageHandler, AnonymousCommunityGiftModes)
{
    using satorino::GiftSubsDisplay;
    MockApplication app(QString::fromUtf8(SETTINGS_DEFAULT));
    initializeHelix(&app.helix);
    auto channel = std::make_shared<TwitchChannel>("fixturegarden");
    for (auto mode : {GiftSubsDisplay::Individual, GiftSubsDisplay::SummaryOnly,
                      GiftSubsDisplay::SummaryWithRecipients})
    {
        getSettings()->satorinoGiftSubsDisplay.setValue(
            qmagicenum::enumNameString(mode));
        for (bool legacy : {false, true})
        {
            VectorMessageSink sink;
            const auto parse = [&](QByteArray tags) {
                auto notice = std::unique_ptr<Communi::IrcMessage>(
                    Communi::IrcMessage::fromData(
                        "@msg-id=" + tags +
                        ";tmi-sent-ts=1700000000000 :tmi.twitch.tv USERNOTICE #fixturegarden",
                        nullptr));
                ASSERT_NE(notice, nullptr);
                IrcMessageHandler::parseMessageInto(notice.get(), sink, channel.get());
            };
            const QByteArray prefix = legacy ? "anon" : "";
            const QByteArray identity = ";login=ananonymousgifter;display-name=AnAnonymousGifter";
            parse(prefix + "submysterygift" + identity +
                  ";msg-param-mass-gift-count=2;msg-param-origin-id=batch;system-msg=Bundle");
            for (const QByteArray &name : {QByteArray("TestLeaf"), QByteArray("TestBud")})
            {
                parse(prefix + "subgift" + identity +
                      (legacy ? "" : ";msg-param-community-gift-id=other;msg-param-origin-id=batch") +
                      ";msg-param-recipient-display-name=" + name + ";system-msg=Gift");
            }
            const auto &rows = sink.messages();
            ASSERT_EQ(rows.size(), mode == GiftSubsDisplay::Individual ? 3U :
                                   mode == GiftSubsDisplay::SummaryOnly ? 1U : 2U);
            EXPECT_EQ(rows.front()->messageText, "Bundle");
            if (mode == GiftSubsDisplay::SummaryWithRecipients)
            {
                EXPECT_EQ(rows.back()->messageText, "Users gifted: TestLeaf, TestBud");
            }
        }
    }
}

TEST(IrcMessageHandler, CommunityGiftDisplayModes)
{
    using satorino::GiftSubsDisplay;
    MockApplication app(QString::fromUtf8(SETTINGS_DEFAULT));
    initializeHelix(&app.helix);
    auto channel = std::make_shared<TwitchChannel>("pajlada");

    const QByteArray summary =
        R"(@msg-id=submysterygift;msg-param-origin-id=100;msg-param-mass-gift-count=2;display-name=Gifter;login=gifter;user-id=123;system-msg=Gifter\sis\sgifting\s2\sTier\s1\sSubs\sto\spajlada's\scommunity!;tmi-sent-ts=1751793597378 :tmi.twitch.tv USERNOTICE #pajlada)";
    const QByteArray firstGift =
        R"(@msg-id=subgift;msg-param-community-gift-id=100;display-name=Gifter;login=gifter;user-id=123;msg-param-recipient-id=11;msg-param-recipient-display-name=First;msg-param-recipient-user-name=first;system-msg=Gifter\sgifted\sa\sTier\s1\ssub\sto\sFirst!;tmi-sent-ts=1751793597379 :tmi.twitch.tv USERNOTICE #pajlada)";
    const QByteArray secondGift =
        R"(@msg-id=subgift;msg-param-community-gift-id=100;display-name=Gifter;login=gifter;user-id=123;msg-param-recipient-id=22;msg-param-recipient-user-name=second;system-msg=Gifter\sgifted\sa\sTier\s1\ssub\sto\ssecond!;tmi-sent-ts=1751793597380 :tmi.twitch.tv USERNOTICE #pajlada)";
    const QByteArray directGift =
        R"(@msg-id=subgift;msg-param-origin-id=200;display-name=Gifter;login=gifter;user-id=123;msg-param-recipient-id=33;msg-param-recipient-display-name=Direct;msg-param-recipient-user-name=direct;system-msg=Gifter\sgifted\sa\sTier\s1\ssub\sto\sDirect!;tmi-sent-ts=1751793597381 :tmi.twitch.tv USERNOTICE #pajlada)";
    const auto parse = [&](const QByteArray &input, MessageSink &sink) {
        auto notice = std::unique_ptr<Communi::IrcMessage>(
            Communi::IrcMessage::fromData(input, nullptr));
        ASSERT_NE(notice, nullptr);
        IrcMessageHandler::parseMessageInto(notice.get(), sink, channel.get());
    };

    for (const auto mode :
         {GiftSubsDisplay::Individual, GiftSubsDisplay::SummaryOnly,
          GiftSubsDisplay::SummaryWithRecipients})
    {
        getSettings()->satorinoGiftSubsDisplay.setValue(
            qmagicenum::enumNameString(mode));
        VectorMessageSink sink({}, MessageFlag::RecentMessage);
        parse(summary, sink);
        parse(firstGift, sink);
        parse(secondGift, sink);
        parse(directGift, sink);

        ASSERT_FALSE(sink.messages().empty());
        EXPECT_EQ(sink.messages().front()->messageText,
                  "Gifter is gifting 2 Tier 1 Subs to pajlada's community!");
        EXPECT_EQ(sink.messages().back()->messageText,
                  "Gifter gifted a Tier 1 sub to Direct!");

        if (mode == GiftSubsDisplay::Individual)
        {
            ASSERT_EQ(sink.messages().size(), 4);
            EXPECT_EQ(sink.messages()[1]->messageText,
                      "Gifter gifted a Tier 1 sub to First!");
        }
        else if (mode == GiftSubsDisplay::SummaryOnly)
        {
            EXPECT_EQ(sink.messages().size(), 2);
        }
        else
        {
            ASSERT_EQ(sink.messages().size(), 3);
            EXPECT_EQ(sink.messages()[1]->messageText,
                      "Users gifted: First, second");
            EXPECT_TRUE(
                sink.messages()[1]->flags.has(MessageFlag::RecentMessage));
        }
    }

    // A truncated history load should still show a recipient with no summary.
    VectorMessageSink truncated;
    parse(firstGift, truncated);
    ASSERT_EQ(truncated.messages().size(), 1);
    EXPECT_EQ(truncated.messages()[0]->messageText,
              "Gifter gifted a Tier 1 sub to First!");
}

TEST(IrcMessageHandler, EmotePriorityCanOverrideAndRestoreTaggedTwitchEmote)
{
    MockApplication app(QString::fromUtf8(SETTINGS_DEFAULT));
    initializeHelix(&app.helix);
    auto channel = std::make_shared<TwitchChannel>("pajlada");
    auto emotes = MockEmotes::channel();
    const auto bttvKappa = emotes.bttv->at(EmoteName{u"Kappa"_s});
    channel->setBttvEmotes(std::move(emotes.bttv));

    const QByteArray raw =
        "@emotes=25:0-4;display-name=nerixyz;id=test;user-id=129546453;"
        "room-id=11148817;tmi-sent-ts=1726662938032 "
        ":nerixyz!nerixyz@nerixyz.tmi.twitch.tv PRIVMSG #pajlada :Kappa";

    for (const bool markdown : {false, true})
    {
        getSettings()->markdownParsing = markdown;
        for (const bool preferBttv : {false, true})
        {
            getSettings()->satorinoEmotePriority.setValue(
                preferBttv ? QStringList{} : QStringList{"Twitch"});
            auto irc = std::unique_ptr<Communi::IrcMessage>(
                Communi::IrcMessage::fromData(raw, nullptr));
            ASSERT_NE(irc, nullptr);

            VectorMessageSink sink;
            IrcMessageHandler::parseMessageInto(irc.get(), sink, channel.get());
            ASSERT_EQ(sink.messages().size(), 1);
            EmotePtr shown;
            for (const auto &element : sink.messages().front()->elements)
            {
                if (auto *emote = dynamic_cast<EmoteElement *>(element.get()))
                {
                    shown = emote->getEmote();
                }
            }
            ASSERT_NE(shown, nullptr);
            EXPECT_EQ(shown->name.string, "Kappa");
            if (preferBttv)
            {
                EXPECT_EQ(shown, bttvKappa);
            }
            else
            {
                EXPECT_EQ(shown->tooltip.string, "Kappa<br>Twitch Emote");
            }
        }
    }
}

TEST_P(TestIrcMessageHandlerP, CloneElements)
{
    auto channel = makeMockTwitchChannel(u"pajlada"_s, *this->snapshot);

    VectorMessageSink sink;

    for (auto prevInput : this->snapshot->param("prevMessages").toArray())
    {
        auto *ircMessage = Communi::IrcMessage::fromData(
            prevInput.toString().toUtf8(), nullptr);
        ASSERT_NE(ircMessage, nullptr);
        IrcMessageHandler::parseMessageInto(ircMessage, sink, channel.get());
        delete ircMessage;
    }

    auto *ircMessage =
        Communi::IrcMessage::fromData(this->snapshot->inputUtf8(), nullptr);
    ASSERT_NE(ircMessage, nullptr);
    IrcMessageHandler::parseMessageInto(ircMessage, sink, channel.get());
    delete ircMessage;

    for (const auto &message : sink.messages())
    {
        for (const auto &original : message->elements)
        {
            auto originalObj = original->toJson();
            auto clonedObj = original->clone()->toJson();
            ASSERT_EQ(originalObj, clonedObj)
                << "\noriginal:\n"
                << QJsonDocument(originalObj).toJson() << "\ncloned:\n"
                << QJsonDocument(clonedObj).toJson();
        }
    }
}

TEST(IrcMessageHandler, DuplicateChannelPointRewardIrcMessageIgnored)
{
    MockApplication app;
    auto channel = std::make_shared<TwitchChannel>("pajlada");
    channel->setRoomId("11148817");

    const auto rewardRedemption = QJsonObject{{
        {u"channel_id"_s, u"11148817"_s},
        {u"id"_s, u"redemption-1"_s},
        {u"user"_s,
         QJsonObject{
             {u"id"_s, u"129546453"_s},
             {u"login"_s, u"nerixyz"_s},
             {u"display_name"_s, u"nerixyz"_s},
         }},
        {u"reward"_s,
         {{
             {u"channel_id"_s, u"11148817"_s},
             {u"cost"_s, 1},
             {u"id"_s, u"31a2344e-0fce-4229-9453-fb2e8b6dd02c"_s},
             {u"is_user_input_required"_s, true},
             {u"title"_s, u"my reward"_s},
         }}},
    }};

    const QByteArray raw =
        "@tmi-sent-ts=1726662938032;subscriber=1;"
        "id=87af876f-5591-4a63-924f-46f465ecd3c4;"
        "room-id=11148817;user-id=129546453;display-name=nerixyz;"
        "badges=subscriber/24;badge-info=subscriber/27;color=#FF0000;"
        "flags=;user-type=;emotes=;"
        "custom-reward-id=31a2344e-0fce-4229-9453-fb2e8b6dd02c "
        ":nerixyz!nerixyz@nerixyz.tmi.twitch.tv PRIVMSG #pajlada "
        ":reward 1";

    auto parse = [&] {
        auto *ircMessage = Communi::IrcMessage::fromData(raw, nullptr);
        ASSERT_NE(ircMessage, nullptr);
        IrcMessageHandler::parseMessageInto(ircMessage, *channel,
                                            channel.get());
        delete ircMessage;
    };

    parse();
    EXPECT_EQ(channel->countMessages(), 1);
    ASSERT_NE(channel->getLastMessage(), nullptr);
    EXPECT_EQ(channel->getLastMessage()->reward, nullptr);

    parse();
    EXPECT_EQ(channel->countMessages(), 1);

    channel->addChannelPointReward(ChannelPointReward(rewardRedemption));
    EXPECT_EQ(channel->countMessages(), 1);
    ASSERT_NE(channel->getLastMessage(), nullptr);
    ASSERT_NE(channel->getLastMessage()->reward, nullptr);
    EXPECT_EQ(channel->getLastMessage()->reward->title, "my reward");
}

// satorino: Twitch emotes in a pin are only described by its fragments.
TEST(SatorinoPinnedEmotes, TagFromFragments)
{
    const auto tag = [](const char *json, const QString &text) {
        rapidjson::Document document;
        document.Parse(json);
        return satorino::pinnedEmotesTag(document, text);
    };
    const char *json = R"({"fragments":[
        {"text":"\u2728\ud83d\ude00 ","content":null},
        {"text":"testHi","content":{"emoteID":"emotesv2_ab","__typename":"Emote"}},
        {"text":" "},
        {"text":"@user","content":{"userID":"1","__typename":"User"}},
        {"text":" "},
        {"text":"Kappa","content":{"emoteID":"25","__typename":"Emote"}}]})";
    EXPECT_EQ(tag(json, QString::fromUtf8("✨😀 testHi @user Kappa")),
              "emotesv2_ab:3-8/25:16-20");
    // ranges would be wrong if the text differs
    EXPECT_EQ(tag(json, "Kappa"), "");
    EXPECT_EQ(tag(R"({"fragments":[{"text":"hi"}]})", "hi"), "");
    EXPECT_EQ(tag(R"({"fragments":[1]})", "hi"), "");
    EXPECT_EQ(tag(R"({"fragments":null})", ""), "");
    EXPECT_EQ(tag("null", ""), "");
}

// satorino: the pin is usually fetched before the channel's emotes.
TEST(SatorinoPinnedEmotes, UsesEmotesLoadedAfterThePin)
{
    MockApplication app;
    auto channel = std::make_shared<TwitchChannel>("twitchdev");
    TwitchChannel::PinnedMessage pin;
    pin.messageId = "pin-id";
    pin.text = "lateEmote Kappa";
    pin.emotes = "25:10-14";
    pin.authorLogin = "user";
    pin.authorName = "User";

    const auto emotes = [&] {
        QStringList names;
        const auto message = satorino::makePinnedMessage(pin, channel.get());
        EXPECT_NE(message, nullptr);
        for (const auto &element : message->elements)
        {
            if (const auto *emote =
                    dynamic_cast<const EmoteElement *>(element.get()))
            {
                names.append(emote->getEmote()->name.string);
            }
            else if (const auto *layered =
                         dynamic_cast<const LayeredEmoteElement *>(
                             element.get()))
            {
                for (const auto &layer : layered->getEmotes())
                {
                    names.append(layer.ptr->name.string);
                }
            }
        }
        return names;
    };

    EXPECT_EQ(emotes(), QStringList{"Kappa"});

    // A copy in chat from before the emotes loaded must not win.
    channel->addMessage(satorino::makePinnedMessage(pin, channel.get()),
                        MessageContext::Repost);
    ASSERT_NE(channel->findMessageByID(u"pin-id"), nullptr);

    QStringList changedRooms;
    const pajlada::Signals::ScopedConnection connection(
        satorino::emoteSetChanged().connect([&](const QString &room) {
            changedRooms.append(room);
        }));
    auto map = std::make_shared<EmoteMap>();
    map->emplace(EmoteName{"lateEmote"},
                 std::make_shared<Emote>(Emote{.name = {"lateEmote"}}));
    channel->setSeventvEmotes(std::move(map));

    EXPECT_EQ(changedRooms, QStringList{channel->roomId()});
    EXPECT_EQ(emotes(), (QStringList{"lateEmote", "Kappa"}));
}

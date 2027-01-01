project(chatterino-test)

option(CHATTERINO_TEST_USE_PUBLIC_HTTPBIN "Use public httpbin for testing network requests" OFF)

set(test_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/main.cpp
    ${CMAKE_CURRENT_LIST_DIR}/resources/test-resources.qrc
    ${CMAKE_CURRENT_LIST_DIR}/src/Test.hpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelChatters.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/AccessGuard.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkCommon.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkConfigurationProvider.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkRequest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkResult.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PotatRequestQueue.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChatterSet.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Emojis.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ExponentialBackoff.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Helpers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RatelimitBucket.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Hotkeys.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/UtilTwitch.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IrcHelpers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchPubSubClient.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IrcMessageHandler.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HighlightController.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FormatTime.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LimitedQueue.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BasicPubSub.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/AsciiArt.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SeventvCdn.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SeventvEventAPI.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BttvLiveUpdates.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Updates.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Filters.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LinkParser.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/InputCompletion.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/XDGDesktopFile.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/XDGHelper.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/XDGDirectory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Selection.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SignalVector.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TabHistory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NotebookTab.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NotebookTabLayout.cpp # satorino: pure layout math
    ${CMAKE_CURRENT_LIST_DIR}/src/NotebookPinnedTabs.cpp # satorino: pin regression tests
    ${CMAKE_CURRENT_LIST_DIR}/src/SplitInput.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LinkInfo.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MessageLayout.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MemoryReclaimer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MessageSimilarity.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/QMagicEnum.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ModerationAction.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Scrollbar.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelView.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Commands.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FlagsEnum.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MessageLayoutContainer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/CancellationToken.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Plugins.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchIrc.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IgnoreController.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/OnceFlag.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IncognitoBrowser.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/EventSubMessages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/WebSocketPool.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchWebSocket.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MessagePacer.cpp # satorino: steady chat flow
    ${CMAKE_CURRENT_LIST_DIR}/src/NativeMessaging.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NotificationController.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HlsPlaylist.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PlaylistRequest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PlayerChannel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/StreamBuffer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ImageUploader.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Image.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchChannel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchUserColor.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FunctionRef.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FolhinhaBadges.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HomiesBadges.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/InputHighlighter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BalancedResolverResults.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/UtilSerializeList.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Aliases.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Settings.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SettingsTransfer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HighlightSounds.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HighlightCommon.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HighlightOutcome.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelHelpers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ColorInput.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BotCommandSuggestions.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoTitlePaint.cpp # satorino: qwebp animation probe
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelHighlights.cpp # satorino: pure keys, lookup, precedence
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelHighlightModel.cpp # satorino: shared phrase tables
    ${CMAKE_CURRENT_LIST_DIR}/src/MentionReply.cpp # satorino: mention reply target regression tests
    ${CMAKE_CURRENT_LIST_DIR}/src/RedeemData.cpp # satorino: reward pins/cache/persistence
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoWrapRow.cpp # satorino: usercard button row wrapping
    ${CMAKE_CURRENT_LIST_DIR}/src/BadgeFarm.cpp # satorino: badge farmer list, progress and playlists
    ${CMAKE_CURRENT_LIST_DIR}/src/RedeemAuto.cpp # satorino: auto redeem timing, limits and errors
    ${CMAKE_CURRENT_LIST_DIR}/src/HiddenBadges.cpp # satorino: badges hidden for single users
    ${CMAKE_CURRENT_LIST_DIR}/src/MentionTabs.cpp # satorino: custom mentions tab routing and storage
    ${CMAKE_CURRENT_LIST_DIR}/src/RedeemVisibility.cpp # satorino: filter defaults/toggles and pin enablement
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoLive.cpp # satorino: live transitions, games, webhook privacy
    ${CMAKE_CURRENT_LIST_DIR}/src/RedeemPinFix.cpp # satorino: final pin order and persistence
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoGames.cpp # satorino: game picker data, migration, colours and stale search tests
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoRaid.cpp # satorino: shared raid feed, policy, cancellation, status and command lookup
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoFlags.cpp # satorino: local room/user store, bounds, merge, priority and persistence
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoSuspiciousUsers.cpp # satorino: native visibility, menus, bounded state and in-flight guards
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoIndicator.cpp # satorino: shared geometry, full fill, star shape and colour regression
    ${CMAKE_CURRENT_LIST_DIR}/src/RedeemPin.cpp # satorino: pin tooltip, broadcaster identity and passive star geometry
    ${CMAKE_CURRENT_LIST_DIR}/src/EmotePriority.cpp # satorino: provider order and missing-provider fallback
    ${CMAKE_CURRENT_LIST_DIR}/src/EmotePopupGroups.cpp # satorino: stable popup subsection grouping
    ${CMAKE_CURRENT_LIST_DIR}/src/CyexDeckBadges.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/CyexTvRendering.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/CyexTv.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ModdexBadges.cpp # satorino: badge list and live changes
    ${CMAKE_CURRENT_LIST_DIR}/src/SeventvLoad.cpp # satorino: 7TV startup
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoReload.cpp # satorino: manual reload results
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoBadges.cpp # satorino: public supporter badge feed
    ${CMAKE_CURRENT_LIST_DIR}/src/SatorinoStartupUpdate.cpp # satorino: release selection
    ${CMAKE_CURRENT_LIST_DIR}/src/SentMessages.cpp # satorino: own messages in fast chats
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchJoinQueue.cpp # satorino: bounded IRC join retries
    ${CMAKE_CURRENT_LIST_DIR}/src/ChatBadgeCycler.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Helix.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/controllers/plugins/PluginTestApp.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/controllers/plugins/LuaUtilitiesTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Contributors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Markdown.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RepeatedMessageDetector.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ClientPredicate.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PinCommand.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SeventvHiddenPaint.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TranslationRequest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/CommandUsage.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChatColorCycler.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelPointsChartStore.cpp
    # Add your new file above this line!

    ${CMAKE_CURRENT_LIST_DIR}/src/lib/Snapshot.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/lib/Snapshot.hpp
    )

add_executable(${PROJECT_NAME} ${test_SOURCES})

if(CHATTERINO_SANITIZER_SUPPORT)
    add_sanitizers(${PROJECT_NAME})
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE chatterino-lib)
target_link_libraries(${PROJECT_NAME} PRIVATE chatterino-mocks)

target_link_libraries(${PROJECT_NAME} PRIVATE gtest gmock)

target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src")

set_target_properties(${PROJECT_NAME}
    PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
    )

if(CHATTERINO_ENABLE_LTO)
    message(STATUS "Enabling LTO for ${PROJECT_NAME}")
    set_property(TARGET ${PROJECT_NAME}
        PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# Instead of using target_compile_definitions here, we generate a config file to
# ensure we have the same definitions on the command line as in chatterino-lib.
# This allows us to reuse the PCH from chatterino-lib.
file(CONFIGURE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/include/chatterino-test/TestConfig.hpp"
    CONTENT [=[
// This file is auto generated by CMake.
#pragma once
#cmakedefine CHATTERINO_TEST_USE_PUBLIC_HTTPBIN
]=]
)

target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # The warnings are stateful, options from target_compile_options get placed
    # before the cxx flags. /W4 enables the initializer warnings.
    string(REGEX REPLACE "/W4\\b" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    target_compile_options(${PROJECT_NAME} PRIVATE
        /W4
        -Wno-missing-designated-field-initializers
        -Wno-missing-field-initializers
    )
endif()

if(USE_PRECOMPILED_HEADERS AND NOT APPLE)
    message(STATUS "Reusing precompiled headers for tests from chatterino-lib")
    target_precompile_headers(${PROJECT_NAME} REUSE_FROM chatterino-lib)
    if (NOT MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # Clang complains about a mismatch between the PCH and the test target
        # where the PCH has POSIX threads enabled, but the target doesn't.
        # chatterino-lib already links to `Threads::Threads` and even if the
        # chatterino-test does the same, CMake doesn't want to add the -pthread
        # flag. Just force it to do so.
        target_compile_options(${PROJECT_NAME} PRIVATE -pthread)
    endif()
endif()

set_target_properties(${PROJECT_NAME}
    PROPERTIES
    AUTORCC ON
    AUTOMOC ON
    )

if (CHATTERINO_STATIC_QT_BUILD)
    qt_import_plugins(${PROJECT_NAME} INCLUDE_BY_TYPE
        platforms Qt::QXcbIntegrationPlugin
        Qt::QMinimalIntegrationPlugin
    )
endif ()

gtest_discover_tests(${PROJECT_NAME}
    DISCOVERY_MODE PRE_TEST
)

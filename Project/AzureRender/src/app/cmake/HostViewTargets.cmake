target_sources(AzurePlatform PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../platform/HeadlessFrontend.cpp")

add_library(AzureHostView STATIC "${CMAKE_CURRENT_LIST_DIR}/../ViewExecution.cpp")
target_link_libraries(AzureHostView PUBLIC AzureRenderCore)

add_library(AzureHostValidation STATIC "${CMAKE_CURRENT_LIST_DIR}/../HostValidationSession.cpp")
target_link_libraries(AzureHostValidation PUBLIC AzureValidation)

target_link_libraries(AzureRenderHost PUBLIC AzureHostValidation)
target_link_libraries(AzurePlayerHost PUBLIC AzureHostValidation)

target_link_libraries(AzureRenderHost PUBLIC AzureHostView)
target_link_libraries(AzurePlayerHost PUBLIC AzureHostView)

if(BUILD_TESTING)
    add_executable(AzureHostGraphResourcesTests tests/HostGraphResourcesTests.cpp)
    target_link_libraries(AzureHostGraphResourcesTests PRIVATE AzureHostView)
    add_test(NAME AzureHost.GraphResources COMMAND AzureHostGraphResourcesTests)
    set_tests_properties(AzureHost.GraphResources PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)

    add_test(NAME AzurePlayer.HeadlessReplay
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_headless_player.py"
            $<TARGET_FILE:AzurePlayer> "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay"
            "${CMAKE_CURRENT_BINARY_DIR}/runs/headless-replay")
    set_tests_properties(AzurePlayer.HeadlessReplay PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 300)
endif()

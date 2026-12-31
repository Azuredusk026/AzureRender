target_sources(AzureRenderEngine PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../DeviceSwapchainHost.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../SwapchainTiming.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../FrameExecutionHost.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../MainViewCamera.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../view/InspectionControls.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../view/InspectionKeys.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../view/ViewNavigation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../reporting/GameObservation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../reporting/RuntimeReport.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../GpuTimingHistory.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../capture/CaptureAttachments.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../capture/CaptureManifest.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../capture/CaptureMaterials.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../capture/CaptureState.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../capture/PerformanceReport.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../capture/FrameResources.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../CaptureReplayService.cpp")

add_library(AzureHostOptions STATIC
    "${CMAKE_CURRENT_LIST_DIR}/../CommandLine.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../QaProfile.cpp")
target_link_libraries(AzureHostOptions PUBLIC AzureRuntime)

target_sources(AzurePlatform PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../platform/HeadlessFrontend.cpp")

add_library(AzureHostView STATIC
    "${CMAKE_CURRENT_LIST_DIR}/../HudGeometry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../ViewExecution.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../RenderGraphReport.cpp")
target_include_directories(AzureHostView PRIVATE "${STB_INCLUDE_DIR}")
target_link_libraries(AzureHostView PUBLIC AzureRenderCore PRIVATE nlohmann_json::nlohmann_json Imath::Imath)

add_library(AzureHostValidation STATIC "${CMAKE_CURRENT_LIST_DIR}/../HostValidationSession.cpp")
target_link_libraries(AzureHostValidation PUBLIC AzureValidation)

if(BUILD_TESTING)
    add_executable(AzureDeviceSwapchainTests "${CMAKE_CURRENT_LIST_DIR}/../tests/DeviceSwapchainTests.cpp")
    target_link_libraries(AzureDeviceSwapchainTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.FrameSynchronization COMMAND AzureDeviceSwapchainTests)
    add_test(NAME AzureHost.DeviceSwapchainGpu COMMAND AzureDeviceSwapchainTests --gpu)
    set_tests_properties(AzureHost.DeviceSwapchainGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 90)

    add_executable(AzureViewTimestampTests "${CMAKE_CURRENT_LIST_DIR}/../tests/ViewTimestampTests.cpp")
    target_link_libraries(AzureViewTimestampTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.ViewTimestamps COMMAND AzureViewTimestampTests)

    add_executable(AzureCaptureManifestTests "${CMAKE_CURRENT_LIST_DIR}/../tests/CaptureManifestTests.cpp")
    target_link_libraries(AzureCaptureManifestTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.CaptureManifest COMMAND AzureCaptureManifestTests
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/project.azureproject")

    add_executable(AzureInspectionTests "${CMAKE_CURRENT_LIST_DIR}/../tests/InspectionTests.cpp")
    target_link_libraries(AzureInspectionTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.Inspection COMMAND AzureInspectionTests
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/showcase_looks.json")

    add_executable(AzureRuntimeReportTests "${CMAKE_CURRENT_LIST_DIR}/../tests/RuntimeReportTests.cpp")
    target_link_libraries(AzureRuntimeReportTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.RuntimeReport COMMAND AzureRuntimeReportTests
        "${CMAKE_CURRENT_BINARY_DIR}/runs/runtime-report")

    add_executable(AzureMainViewCameraTests "${CMAKE_CURRENT_LIST_DIR}/../tests/MainViewCameraTests.cpp")
    target_link_libraries(AzureMainViewCameraTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.MainViewCamera COMMAND AzureMainViewCameraTests)

    add_executable(AzureFrameExecutionTests "${CMAKE_CURRENT_LIST_DIR}/../tests/FrameExecutionTests.cpp")
    target_link_libraries(AzureFrameExecutionTests PRIVATE AzureBuildOptions)
    target_include_directories(AzureFrameExecutionTests PRIVATE "${Vulkan_INCLUDE_DIRS}")
    add_test(NAME AzureHost.FrameExecution COMMAND AzureFrameExecutionTests)

    add_executable(AzureCaptureReplayTests "${CMAKE_CURRENT_LIST_DIR}/../tests/CaptureReplayTests.cpp")
    target_link_libraries(AzureCaptureReplayTests PRIVATE AzurePlayerHost)
    add_test(NAME AzureHost.CaptureReplay COMMAND AzureCaptureReplayTests
        "${CMAKE_CURRENT_BINARY_DIR}/runs/capture-replay")

    add_executable(AzureHostGraphResourcesTests tests/HostGraphResourcesTests.cpp)
    target_link_libraries(AzureHostGraphResourcesTests PRIVATE AzureHostView)
    add_test(NAME AzureHost.GraphResources COMMAND AzureHostGraphResourcesTests)
    set_tests_properties(AzureHost.GraphResources PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)

    add_test(NAME AzurePlayer.HeadlessReplay
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_headless_player.py"
            $<TARGET_FILE:AzurePlayer> "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay"
            "${CMAKE_CURRENT_BINARY_DIR}/runs/headless-replay")
    set_tests_properties(AzurePlayer.HeadlessReplay PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 300)
endif()

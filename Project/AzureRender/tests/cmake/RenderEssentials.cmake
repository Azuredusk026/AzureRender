# These checks run in both the full workspace and the source review package.
add_executable(AzureRenderCommandLineTests tests/CommandLineTests.cpp)
target_link_libraries(AzureRenderCommandLineTests PRIVATE AzureHostOptions)
add_test(NAME AzureRender.CommandLine COMMAND AzureRenderCommandLineTests)

add_executable(AzureVulkanDeviceOptionsTests tests/VulkanDeviceOptionsTests.cpp)
target_link_libraries(AzureVulkanDeviceOptionsTests PRIVATE AzureRhi)
add_test(NAME AzureRender.VulkanDeviceOptions COMMAND AzureVulkanDeviceOptionsTests)

add_executable(AzureDisplayPipelinesTests tests/DisplayPipelinesTests.cpp)
target_link_libraries(AzureDisplayPipelinesTests PRIVATE AzureHostView)
add_dependencies(AzureDisplayPipelinesTests AzureRuntimeShaders)
add_test(NAME AzureHost.DisplayPipelines COMMAND AzureDisplayPipelinesTests "${SHADER_BINARY_DIR}")
add_test(NAME AzureRender.SceneShaderLayout COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_scene_shader_layout.py" "${CMAKE_CURRENT_BINARY_DIR}/shader-reload.json")

add_executable(AzureRenderGraphBlackboardTests tests/RenderGraphBlackboardTests.cpp)
target_include_directories(AzureRenderGraphBlackboardTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.RenderGraphBlackboard COMMAND AzureRenderGraphBlackboardTests)
add_executable(AzureUniversalFrameDataTests tests/render/UniversalFrameDataTests.cpp)
target_link_libraries(AzureUniversalFrameDataTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.UniversalFrameData COMMAND AzureUniversalFrameDataTests)
add_executable(AzureRenderRenderGraphTests tests/RenderGraphTests.cpp)
target_include_directories(AzureRenderRenderGraphTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderRenderGraphTests PRIVATE AzureGraph AzureRhi)
add_test(NAME AzureRender.RenderGraph COMMAND AzureRenderRenderGraphTests)
add_executable(AzureRenderGraphGroupTests tests/RenderGraphGroupTests.cpp)
target_link_libraries(AzureRenderGraphGroupTests PRIVATE AzureHostView AzureRhi nlohmann_json::nlohmann_json)
add_test(NAME AzureRender.RenderGraphGroups COMMAND AzureRenderGraphGroupTests)
add_executable(AzureGraphResourceTests tests/RenderGraphResourceTests.cpp)
target_link_libraries(AzureGraphResourceTests PRIVATE AzureGraph AzureRhi)
add_test(NAME AzureRender.GraphResources COMMAND AzureGraphResourceTests)

add_executable(AzureRenderClusteredLightGridTests tests/ClusteredLightGridTests.cpp)
target_include_directories(AzureRenderClusteredLightGridTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.ClusteredLightGrid COMMAND AzureRenderClusteredLightGridTests)
add_executable(AzureRenderClusteredLightReceiverTests tests/ClusteredLightReceiverTests.cpp)
target_include_directories(AzureRenderClusteredLightReceiverTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.ClusteredLightReceiver COMMAND AzureRenderClusteredLightReceiverTests)
add_executable(AzureRenderBloomPyramidTests tests/BloomPyramidTests.cpp)
target_link_libraries(AzureRenderBloomPyramidTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.BloomPyramid COMMAND AzureRenderBloomPyramidTests)
add_executable(AzureRenderComputePassTests tests/ComputePassTests.cpp)
target_link_libraries(AzureRenderComputePassTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ComputePass COMMAND AzureRenderComputePassTests)

add_executable(AzureRenderNullRhiTests tests/NullRhiTests.cpp)
target_link_libraries(AzureRenderNullRhiTests PRIVATE AzureRhi)
add_test(
    NAME AzureRender.NullRhi
    COMMAND AzureRenderNullRhiTests)
add_executable(AzureRenderNullRhiPassTests tests/NullRhiPassTests.cpp)
target_link_libraries(AzureRenderNullRhiPassTests PRIVATE AzureSceneRenderers)
add_dependencies(AzureRenderNullRhiPassTests AzureRenderShaders)
target_compile_definitions(
    AzureRenderNullRhiPassTests PRIVATE
    AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(
    NAME AzureRender.NullRhiPass
    COMMAND AzureRenderNullRhiPassTests "${SHADER_BINARY_DIR}")

add_executable(AzureViewBatchingTests tests/ViewBatchingTests.cpp)
target_link_libraries(AzureViewBatchingTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ViewBatching COMMAND AzureViewBatchingTests)

add_executable(AzureSceneMaterialFrameTests tests/SceneMaterialFrameTests.cpp)
target_link_libraries(AzureSceneMaterialFrameTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.SceneMaterialFrame COMMAND AzureSceneMaterialFrameTests)

add_executable(AzureRenderOnlyProjectTests tests/RenderOnlyProjectTests.cpp)
target_link_libraries(AzureRenderOnlyProjectTests PRIVATE AzureRenderOnly AzureGameplay)
add_test(NAME AzureEngine.RenderOnlyProject COMMAND AzureRenderOnlyProjectTests)
add_executable(AzureCameraTargetViewsTests tests/render/CameraTargetViewsTests.cpp)
target_link_libraries(AzureCameraTargetViewsTests PRIVATE AzureRuntime)
add_dependencies(AzureCameraTargetViewsTests AzureRuntimeShaders)
add_test(NAME AzureEngine.CameraTargetViews COMMAND AzureCameraTargetViewsTests "${SHADER_BINARY_DIR}")

add_executable(AzureMeshCameraTests tests/render/MeshCameraTests.cpp)
target_link_libraries(AzureMeshCameraTests PRIVATE AzureSceneRenderers AzureRuntime)
target_compile_definitions(AzureMeshCameraTests PRIVATE AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(AzureMeshCameraTests AzureRenderShaders)
add_test(NAME AzureRender.MeshCamera COMMAND AzureMeshCameraTests "${SHADER_BINARY_DIR}")

add_executable(AzureMeshProfilesGpuTests tests/render/MeshProfilesGpuTests.cpp)
target_link_libraries(AzureMeshProfilesGpuTests PRIVATE AzureSceneRenderers)
target_compile_definitions(AzureMeshProfilesGpuTests PRIVATE AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(AzureMeshProfilesGpuTests AzureRenderShaders)
add_test(NAME AzureRender.MeshProfilesGpu COMMAND AzureMeshProfilesGpuTests "${SHADER_BINARY_DIR}")
set_tests_properties(AzureRender.MeshProfilesGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 75 SKIP_RETURN_CODE 77)

add_executable(AzureScreenEffectsTests tests/ScreenEffectsTests.cpp)
target_link_libraries(AzureScreenEffectsTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.ScreenEffects COMMAND AzureScreenEffectsTests)

add_executable(AzureHudGeometryTests tests/HudGeometryTests.cpp)
target_link_libraries(AzureHudGeometryTests PRIVATE AzureHostView)
add_test(NAME AzureHost.HudGeometry COMMAND AzureHudGeometryTests)

add_test(NAME AzureEngine.RenderReviewDemo COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_render_review_demo.py" --player $<TARGET_FILE:AzurePlayer>)

add_executable(AzureHotReloadTests tests/HotReloadTests.cpp)
target_link_libraries(AzureHotReloadTests PRIVATE AzureDevtools)
if(WIN32)
    add_test(NAME AzureRender.HotReload COMMAND AzureHotReloadTests
        "$<TARGET_FILE:Vulkan::glslc>" "${CMAKE_CURRENT_BINARY_DIR}/hot-reload-tests")
    add_executable(AzureProcessRunnerTests tests/ProcessRunnerTests.cpp)
    target_link_libraries(AzureProcessRunnerTests PRIVATE AzureNativeProcess)
    add_test(NAME AzurePlatform.ProcessRunner COMMAND AzureProcessRunnerTests)
endif()

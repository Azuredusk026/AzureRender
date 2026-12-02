add_executable(AzureRuntimeLifecycleTests tests/RuntimeLifecycleTests.cpp)
target_link_libraries(AzureRuntimeLifecycleTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.RuntimeLifecycle COMMAND AzureRuntimeLifecycleTests)
add_executable(AzureRuntimeSceneSnapshotCacheTests tests/RuntimeSceneSnapshotCacheTests.cpp)
add_executable(AzurePreviousTransformSnapshotTests tests/PreviousTransformSnapshotTests.cpp)
target_link_libraries(AzurePreviousTransformSnapshotTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.PreviousTransformSnapshot COMMAND AzurePreviousTransformSnapshotTests)
add_executable(AzureSceneTransformCacheTests tests/SceneTransformCacheTests.cpp)
target_link_libraries(AzureSceneTransformCacheTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.SceneTransformCache COMMAND AzureSceneTransformCacheTests)
target_link_libraries(AzureRuntimeSceneSnapshotCacheTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.RuntimeSceneSnapshotCache COMMAND AzureRuntimeSceneSnapshotCacheTests)
add_executable(AzureRuntimeRenderSnapshotCacheTests tests/RuntimeRenderSnapshotCacheTests.cpp)
target_link_libraries(AzureRuntimeRenderSnapshotCacheTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.RuntimeRenderSnapshotCache COMMAND AzureRuntimeRenderSnapshotCacheTests)
add_executable(AzureRenderEnvironmentAssetTests tests/EnvironmentAssetTests.cpp src/render/EnvironmentAsset.cpp src/render/EnvironmentCubeTexture.cpp src/rhi/NullRhi.cpp src/assets/image/ImageCodec.cpp
src/assets/image/TextureContainerAdapter.cpp)
target_include_directories(AzureRenderEnvironmentAssetTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${STB_INCLUDE_DIR}")
target_sources(AzureRenderEnvironmentAssetTests PRIVATE src/assets/image/SvgCodec.cpp)
target_link_libraries(AzureRenderEnvironmentAssetTests PRIVATE pugixml::pugixml Vulkan::Vulkan Microsoft::DirectXTex KTX::ktx OpenEXR::OpenEXR TIFF::TIFF WebP::webp)
add_test(NAME AzureRender.EnvironmentAsset COMMAND AzureRenderEnvironmentAssetTests)
add_executable(AzureRenderGraphBlackboardTests tests/RenderGraphBlackboardTests.cpp)
target_include_directories(AzureRenderGraphBlackboardTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.RenderGraphBlackboard COMMAND AzureRenderGraphBlackboardTests)
add_executable(AzureRenderRenderGraphTests tests/RenderGraphTests.cpp src/rhi/NullRhi.cpp)
target_include_directories(AzureRenderRenderGraphTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderRenderGraphTests PRIVATE AzureGraph)
add_test(NAME AzureRender.RenderGraph COMMAND AzureRenderRenderGraphTests)
add_executable(AzureGraphResourceTests tests/RenderGraphResourceTests.cpp)
target_link_libraries(AzureGraphResourceTests PRIVATE AzureGraph)
add_test(NAME AzureRender.GraphResources COMMAND AzureGraphResourceTests)
add_executable(AzureQueueOwnershipTests tests/QueueOwnershipTests.cpp)
target_link_libraries(AzureQueueOwnershipTests PRIVATE AzureRenderCore)
add_dependencies(AzureQueueOwnershipTests AzureRenderShaders)
add_test(NAME AzureRender.QueueOwnership COMMAND AzureQueueOwnershipTests "${SHADER_BINARY_DIR}/stable_key_sort.comp.spv")
set_tests_properties(AzureRender.QueueOwnership PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_executable(AzureGraphVulkanImageTests tests/RenderGraphVulkanImageTests.cpp)
target_link_libraries(AzureGraphVulkanImageTests PRIVATE AzureGraph AzureRhi)
add_dependencies(AzureGraphVulkanImageTests AzureRenderShaders)
add_test(NAME AzureRender.GraphVulkanImages COMMAND AzureGraphVulkanImageTests "${SHADER_BINARY_DIR}")
add_test(NAME AzureRender.GraphDynamicRenderingKHR COMMAND AzureGraphVulkanImageTests "${SHADER_BINARY_DIR}" --khr)
set_tests_properties(AzureRender.GraphDynamicRenderingKHR PROPERTIES SKIP_RETURN_CODE 77)
add_executable(AzureRenderTransientResourcePoolTests tests/TransientResourcePoolTests.cpp src/render/TransientResourcePool.cpp src/rhi/NullRhi.cpp)
target_include_directories(AzureRenderTransientResourcePoolTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderTransientResourcePoolTests PRIVATE Vulkan::Vulkan)
add_test(NAME AzureRender.TransientResourcePool COMMAND AzureRenderTransientResourcePoolTests)
add_executable(AzureRenderLightBufferTests tests/LightBufferTests.cpp)
target_link_libraries(AzureRenderLightBufferTests PRIVATE nlohmann_json::nlohmann_json)
target_include_directories(AzureRenderLightBufferTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.LightBuffer COMMAND AzureRenderLightBufferTests)
add_executable(AzureRenderReflectionProbeTests tests/ReflectionProbeTests.cpp)
target_include_directories(AzureRenderReflectionProbeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderReflectionProbeTests PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(AzureRenderReflectionProbeTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
add_test(NAME AzureRender.ReflectionProbe COMMAND AzureRenderReflectionProbeTests)
add_executable(AzureReflectionProbeFieldGpuTests tests/ReflectionProbeFieldGpuTests.cpp)
target_link_libraries(AzureReflectionProbeFieldGpuTests PRIVATE AzureRenderCore)
add_dependencies(AzureReflectionProbeFieldGpuTests AzureRenderShaders)
add_test(NAME AzureRender.ReflectionProbeFieldGpu COMMAND AzureReflectionProbeFieldGpuTests "${SHADER_BINARY_DIR}/reflection_probe_field_test.comp.spv")
foreach(_mode sphere rotated no-projection adapted priority)
    add_test(NAME AzureRender.ReflectionProbeFieldGpu.${_mode} COMMAND AzureReflectionProbeFieldGpuTests "${SHADER_BINARY_DIR}/reflection_probe_field_test.comp.spv" --${_mode})
    set_tests_properties(AzureRender.ReflectionProbeFieldGpu.${_mode} PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
endforeach()
set_tests_properties(AzureRender.ReflectionProbeFieldGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_test(NAME AzureEngine.SurfaceFacingGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/surface_facing_lab.py" --player "$<TARGET_FILE:AzurePlayer>")
add_test(NAME AzureEngine.SurfaceUvGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/surface_uv_lab.py" --player "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureEngine.SurfaceUvGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
add_test(NAME AzureEngine.ReflectionProbeHairGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/probe_field_hair_lab.py" --player "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureEngine.SurfaceFacingGpu AzureEngine.ReflectionProbeHairGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
add_test(NAME AzureEngine.ReflectionProbeFieldGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/probe_field_lab.py" --player "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureEngine.ReflectionProbeFieldGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
add_executable(AzureReflectionProbeFieldTests tests/ReflectionProbeFieldTests.cpp)
target_include_directories(AzureReflectionProbeFieldTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureReflectionProbeFieldTests PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME AzureRender.ReflectionProbeField COMMAND AzureReflectionProbeFieldTests)
add_executable(AzureOctahedralEnvironmentTests tests/OctahedralEnvironmentTests.cpp)
target_include_directories(AzureOctahedralEnvironmentTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.OctahedralEnvironment COMMAND AzureOctahedralEnvironmentTests)
add_executable(AzureOctahedralEnvironmentOwnerTests tests/OctahedralEnvironmentOwnerTests.cpp src/rhi/NullRhi.cpp)
target_include_directories(AzureOctahedralEnvironmentOwnerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureOctahedralEnvironmentOwnerTests PRIVATE Vulkan::Vulkan)
add_test(NAME AzureRender.OctahedralEnvironmentOwner COMMAND AzureOctahedralEnvironmentOwnerTests)
add_executable(AzureOctahedralEnvironmentGpuTests tests/OctahedralEnvironmentGpuTests.cpp)
target_link_libraries(AzureOctahedralEnvironmentGpuTests PRIVATE AzureRenderCore)
add_dependencies(AzureOctahedralEnvironmentGpuTests AzureRenderShaders)
add_test(NAME AzureRender.OctahedralEnvironmentGpu COMMAND AzureOctahedralEnvironmentGpuTests "${SHADER_BINARY_DIR}/octahedral_environment_test.comp.spv")
add_test(NAME AzureRender.OctahedralEnvironmentGpu.Mathematical COMMAND AzureOctahedralEnvironmentGpuTests "${SHADER_BINARY_DIR}/octahedral_environment_test.comp.spv" --mathematical)
set_tests_properties(AzureRender.OctahedralEnvironmentGpu AzureRender.OctahedralEnvironmentGpu.Mathematical PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
if(Python3_Interpreter_FOUND)
    add_test(NAME AzureRender.DiffuseEnvironmentReuseGpu
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_diffuse_environment_reuse.py"
            "$<TARGET_FILE:Vulkan::glslc>" "$<TARGET_FILE:AzureOctahedralEnvironmentGpuTests>")
    set_tests_properties(AzureRender.DiffuseEnvironmentReuseGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 60)
endif()
add_executable(AzureRenderIrradianceVolumeTests tests/IrradianceVolumeTests.cpp)
target_include_directories(AzureRenderIrradianceVolumeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(AzureRenderIrradianceVolumeTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
add_test(NAME AzureRender.IrradianceVolume COMMAND AzureRenderIrradianceVolumeTests)
add_executable(AzureIrradianceGridGpuDataTests tests/IrradianceGridGpuDataTests.cpp)
target_include_directories(AzureIrradianceGridGpuDataTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(AzureIrradianceGridGpuDataTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
add_test(NAME AzureRender.IrradianceGridGpuData COMMAND AzureIrradianceGridGpuDataTests "${CMAKE_CURRENT_BINARY_DIR}/irradiance-grid-fixture.aziv")
add_executable(AzureIrradianceGridGpuTests tests/IrradianceGridGpuTests.cpp)
target_link_libraries(AzureIrradianceGridGpuTests PRIVATE AzureRenderCore)
add_dependencies(AzureIrradianceGridGpuTests AzureRenderShaders)
add_test(NAME AzureRender.IrradianceGridGpu COMMAND AzureIrradianceGridGpuTests "${SHADER_BINARY_DIR}/irradiance_grid_test.comp.spv")
set_tests_properties(AzureRender.IrradianceGridGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_executable(AzureIrradianceClipmapTests tests/IrradianceClipmapTests.cpp)
target_include_directories(AzureIrradianceClipmapTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.IrradianceClipmap COMMAND AzureIrradianceClipmapTests "${CMAKE_CURRENT_BINARY_DIR}/clipmap-contract/fixture.azic")
add_executable(AzureIrradianceClipmapOwnerTests tests/IrradianceClipmapOwnerTests.cpp src/rhi/NullRhi.cpp)
target_include_directories(AzureIrradianceClipmapOwnerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureIrradianceClipmapOwnerTests PRIVATE Vulkan::Vulkan)
add_test(NAME AzureRender.IrradianceClipmapOwner COMMAND AzureIrradianceClipmapOwnerTests)
add_executable(AzureIrradianceClipmapGpuTests tests/IrradianceClipmapGpuTests.cpp)
target_link_libraries(AzureIrradianceClipmapGpuTests PRIVATE AzureRenderCore)
add_dependencies(AzureIrradianceClipmapGpuTests AzureRenderShaders)
add_test(NAME AzureRender.IrradianceClipmapGpu COMMAND AzureIrradianceClipmapGpuTests "${SHADER_BINARY_DIR}/irradiance_clipmap_test.comp.spv")
add_test(NAME AzureRender.IrradianceClipmapGpu.Disabled COMMAND AzureIrradianceClipmapGpuTests "${SHADER_BINARY_DIR}/irradiance_clipmap_test.comp.spv" --disabled)
add_test(NAME AzureRender.IrradianceClipmapGpu.Mirrored COMMAND AzureIrradianceClipmapGpuTests "${SHADER_BINARY_DIR}/irradiance_clipmap_test.comp.spv" --mirrored)
set_tests_properties(AzureRender.IrradianceClipmapGpu AzureRender.IrradianceClipmapGpu.Disabled AzureRender.IrradianceClipmapGpu.Mirrored PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_test(NAME AzureRender.IrradianceClipmapSceneGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/irradiance_clipmap_lab.py" --player "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureRender.IrradianceClipmapSceneGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
add_executable(AzureIrradianceQueryTests tests/IrradianceQueryTests.cpp)
target_include_directories(AzureIrradianceQueryTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureIrradianceQueryTests PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME AzureRender.IrradianceQuery COMMAND AzureIrradianceQueryTests)
add_executable(AzureIrradianceQueryGpuTests tests/IrradianceQueryGpuTests.cpp)
target_link_libraries(AzureIrradianceQueryGpuTests PRIVATE AzureRenderCore)
add_dependencies(AzureIrradianceQueryGpuTests AzureRenderShaders)
add_test(NAME AzureRender.IrradianceQueryGpu COMMAND AzureIrradianceQueryGpuTests "${SHADER_BINARY_DIR}/irradiance_query_test.comp.spv")
set_tests_properties(AzureRender.IrradianceQueryGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_executable(AzureRenderCascadedShadowTests tests/CascadedShadowTests.cpp)
target_include_directories(AzureRenderCascadedShadowTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.CascadedShadow COMMAND AzureRenderCascadedShadowTests)
add_executable(AzureRenderClusteredLightGridTests tests/ClusteredLightGridTests.cpp)
target_include_directories(AzureRenderClusteredLightGridTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.ClusteredLightGrid COMMAND AzureRenderClusteredLightGridTests)
add_executable(AzureRenderClusteredLightReceiverTests tests/ClusteredLightReceiverTests.cpp)
target_include_directories(AzureRenderClusteredLightReceiverTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.ClusteredLightReceiver COMMAND AzureRenderClusteredLightReceiverTests)
add_executable(
    AzureRenderComputePassTests
    tests/ComputePassTests.cpp
    src/render/ComputePass.cpp
    src/render/ComputePass.hpp
    src/rhi/NullRhi.cpp
    src/rhi/NullRhi.hpp)
target_include_directories(AzureRenderComputePassTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderComputePassTests PRIVATE Vulkan::Vulkan)
add_test(NAME AzureRender.ComputePass COMMAND AzureRenderComputePassTests)
add_executable(AzureRenderFrameTaskSchedulerTests tests/FrameTaskSchedulerTests.cpp)
target_include_directories(AzureRenderFrameTaskSchedulerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderFrameTaskSchedulerTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.FrameTaskScheduler COMMAND AzureRenderFrameTaskSchedulerTests)
add_executable(AzureRenderSurfaceLifecycleTests tests/SurfaceLifecycleTests.cpp)
target_sources(AzureRenderSurfaceLifecycleTests PRIVATE src/editor/documents/EditorTaskService.cpp)
target_include_directories(AzureRenderSurfaceLifecycleTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderSurfaceLifecycleTests PRIVATE AzureValidation)
add_test(NAME AzureRender.SurfaceLifecycle COMMAND AzureRenderSurfaceLifecycleTests)
add_executable(AzureRenderCommandLineTests tests/CommandLineTests.cpp)
target_link_libraries(AzureRenderCommandLineTests PRIVATE AzureRuntime)
add_test(
    NAME AzureRender.CommandLine
    COMMAND AzureRenderCommandLineTests)
add_executable(
    AzureRenderEditorCameraTests
    tests/EditorCameraControllerTests.cpp
    src/editor/EditorCameraController.cpp
    src/editor/EditorCameraController.hpp
)
target_include_directories(
    AzureRenderEditorCameraTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureRenderEditorCameraTests PRIVATE nlohmann_json::nlohmann_json)
add_test(
    NAME AzureRender.EditorCameraController
    COMMAND AzureRenderEditorCameraTests)
add_executable(AzureEditorInputRouterTests tests/EditorInputRouterTests.cpp src/editor/input/EditorInputRouter.cpp)
add_executable(AzureSelectionBoundsTests tests/SelectionBoundsTests.cpp)
target_link_libraries(AzureSelectionBoundsTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.SelectionBounds COMMAND AzureSelectionBoundsTests)
add_executable(AzureTransformEditingTests tests/TransformEditingTests.cpp)
target_link_libraries(AzureTransformEditingTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.TransformEditing COMMAND AzureTransformEditingTests)
add_executable(AzureGizmoControllerTests tests/GizmoControllerTests.cpp)
add_executable(AzureAssetDeformationTests tests/AssetDeformationTests.cpp)
target_link_libraries(AzureAssetDeformationTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.AssetDeformation COMMAND AzureAssetDeformationTests)
target_link_libraries(AzureGizmoControllerTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.GizmoController COMMAND AzureGizmoControllerTests)
add_executable(AzureSelectionServiceTests tests/SelectionServiceTests.cpp)
add_executable(AzureEditorNodeAdditionTests tests/EditorNodeAdditionTests.cpp)
target_link_libraries(AzureEditorNodeAdditionTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.NodeAddition COMMAND AzureEditorNodeAdditionTests)
target_link_libraries(AzureSelectionServiceTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.SelectionService COMMAND AzureSelectionServiceTests)
add_executable(AzureEditorContentWorkflowTests tests/EditorContentWorkflowTests.cpp)
target_link_libraries(AzureEditorContentWorkflowTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.ContentWorkflow COMMAND AzureEditorContentWorkflowTests)
add_executable(AzureEditorTaskServiceTests tests/EditorTaskServiceTests.cpp)
target_link_libraries(AzureEditorTaskServiceTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.TaskService COMMAND AzureEditorTaskServiceTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf")
add_executable(AzureEditorAssetWorkflowTests tests/EditorAssetWorkflowTests.cpp)
target_link_libraries(AzureEditorAssetWorkflowTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.AssetWorkflow COMMAND AzureEditorAssetWorkflowTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf")
target_include_directories(AzureEditorInputRouterTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.EditorInputRouter COMMAND AzureEditorInputRouterTests)
add_executable(AzureEditorCameraServiceTests tests/EditorCameraServiceTests.cpp)
target_link_libraries(AzureEditorCameraServiceTests PRIVATE AzureEditor)
add_test(NAME AzureRender.EditorCameraService COMMAND AzureEditorCameraServiceTests)
add_executable(AzureDocumentBackupTests tests/DocumentBackupTests.cpp)
target_link_libraries(AzureDocumentBackupTests PRIVATE AzureEditor)
add_test(NAME AzureRender.DocumentBackup COMMAND AzureDocumentBackupTests)
add_executable(AzureDocumentActionGuardTests tests/DocumentActionGuardTests.cpp)
target_link_libraries(AzureDocumentActionGuardTests PRIVATE AzureEditor)
add_test(NAME AzureRender.DocumentActionGuard COMMAND AzureDocumentActionGuardTests)
if(Python3_Interpreter_FOUND)
    add_test(NAME AzureEditor.ContentGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_content.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/u7/content")
    set_tests_properties(AzureEditor.ContentGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
    if(WIN32)
        add_test(NAME AzureEditor.NativeInputGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_native_viewport.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/p4/native")
        set_tests_properties(AzureEditor.NativeInputGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 240)
    endif()
    add_test(NAME AzureEditor.UsabilityGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_usability.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/u5/usability")
    add_test(NAME AzureEditor.SceneContainerGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_scene_container.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/ux/scene-container")
    set_tests_properties(AzureEditor.SceneContainerGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
    add_test(NAME AzureEditor.DocumentGuardGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_document_guard.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/u5/documents")
    add_test(NAME AzureEditor.ContentScanWait COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_content_wait.py")
    set_tests_properties(AzureEditor.UsabilityGpu AzureEditor.DocumentGuardGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 240)
endif()
add_executable(AzureRenderEditorSessionTests tests/EditorSessionTests.cpp)
target_link_libraries(AzureRenderEditorSessionTests PRIVATE AzureEditor)
add_test(
    NAME AzureRender.EditorSession
    COMMAND AzureRenderEditorSessionTests)
add_executable(
    AzureRenderEcsTests
    tests/EcsTests.cpp)
target_include_directories(
    AzureRenderEcsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(
    NAME AzureRender.Ecs
    COMMAND AzureRenderEcsTests)
add_executable(
    AzureRenderPickMathTests
    tests/PickMathTests.cpp)
target_include_directories(
    AzureRenderPickMathTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(
    AzureRenderPickMathTests PRIVATE Vulkan::Vulkan)
add_test(
    NAME AzureRender.PickMath
    COMMAND AzureRenderPickMathTests)
add_executable(
    AzureRenderSceneModelTests
    tests/SceneModelTests.cpp
    src/runtime/SceneDocument.cpp
    src/editor/SceneModel.hpp
    src/render/RenderSettings.cpp
    src/render/RenderSettings.hpp
)
target_include_directories(
    AzureRenderSceneModelTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(
    AzureRenderSceneModelTests PRIVATE AzureRuntime nlohmann_json::nlohmann_json)
# These test executables use assert as their verification contract.
target_compile_options(AzureRenderSceneModelTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
target_compile_definitions(
    AzureRenderSceneModelTests PRIVATE
    AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(
    NAME AzureRender.SceneModel
    COMMAND AzureRenderSceneModelTests)
add_executable(
    AzureRenderRuntimeDiagnosticsTests
    tests/RuntimeDiagnosticsTests.cpp
    src/diagnostics/RuntimeDiagnostics.cpp
    src/diagnostics/RuntimeDiagnostics.hpp
)
target_include_directories(
    AzureRenderRuntimeDiagnosticsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(AzureRenderRuntimeDiagnosticsTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
add_test(
    NAME AzureRender.RuntimeDiagnostics
    COMMAND AzureRenderRuntimeDiagnosticsTests)
add_executable(
    AzureRenderGpuCapabilityReportTests
    tests/GpuCapabilityReportTests.cpp
    src/diagnostics/GpuCapabilityReport.cpp
    src/diagnostics/GpuCapabilityReport.hpp
    src/diagnostics/RuntimeDiagnostics.cpp
    src/diagnostics/RuntimeDiagnostics.hpp
)
target_include_directories(
    AzureRenderGpuCapabilityReportTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(
    AzureRenderGpuCapabilityReportTests PRIVATE
        Vulkan::Vulkan
        nlohmann_json::nlohmann_json)
add_test(
    NAME AzureRender.GpuCapabilityReport
    COMMAND AzureRenderGpuCapabilityReportTests)
add_executable(
    AzureRenderResourceLocatorTests
    tests/ResourceLocatorTests.cpp
    src/resources/ResourceLocator.cpp
    src/resources/ResourceLocator.hpp
    src/diagnostics/RuntimeDiagnostics.cpp
    src/diagnostics/RuntimeDiagnostics.hpp
)
target_include_directories(
    AzureRenderResourceLocatorTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(
    NAME AzureRender.ResourceLocator
    COMMAND AzureRenderResourceLocatorTests)
add_executable(
    AzureRenderExtensionRegistryTests
    tests/ExtensionRegistryTests.cpp
)
target_include_directories(
    AzureRenderExtensionRegistryTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(
    AzureRenderExtensionRegistryTests PRIVATE AzureGraph nlohmann_json::nlohmann_json)
add_test(
    NAME AzureRender.ExtensionRegistry
    COMMAND AzureRenderExtensionRegistryTests)
add_executable(
    AzureRenderUploadRingTests
    tests/UploadRingTests.cpp
)
target_include_directories(
    AzureRenderUploadRingTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(
    NAME AzureRender.UploadRing
    COMMAND AzureRenderUploadRingTests)
add_executable(
    AzureRenderNullRhiTests
    tests/NullRhiTests.cpp
    src/rhi/NullRhi.cpp
)
target_include_directories(
    AzureRenderNullRhiTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(
    AzureRenderNullRhiTests PRIVATE Vulkan::Vulkan)
target_compile_options(AzureRenderNullRhiTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
add_test(
    NAME AzureRender.NullRhi
    COMMAND AzureRenderNullRhiTests)
add_executable(AzureRenderNullRhiPassTests tests/NullRhiPassTests.cpp)
target_link_libraries(AzureRenderNullRhiPassTests PRIVATE AzureRenderCore)
add_dependencies(AzureRenderNullRhiPassTests AzureRenderShaders)
target_compile_options(AzureRenderNullRhiPassTests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
target_compile_definitions(
    AzureRenderNullRhiPassTests PRIVATE
    AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(
    NAME AzureRender.NullRhiPass
    COMMAND AzureRenderNullRhiPassTests "${SHADER_BINARY_DIR}")
add_executable(
    AzureRenderSceneGraphTests
    tests/SceneGraphTests.cpp
)
target_include_directories(
    AzureRenderSceneGraphTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(
    AzureRenderSceneGraphTests PRIVATE Vulkan::Vulkan)
add_test(
    NAME AzureRender.SceneGraph
    COMMAND AzureRenderSceneGraphTests)

# GPU visual regression. This needs a working Vulkan device, so it is
# registered only when Python and the tooling are present and it reports
# "skipped" rather than failing on machines without a usable GPU.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(
        NAME AzureRender.VisualRegression
        COMMAND
            "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_visual_regression.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --tolerance strict
            "--renderer-arg=--qa-presentation" "--renderer-arg=showcase"
            --output-dir "${CMAKE_CURRENT_BINARY_DIR}/visual-regression"
            --summary
                "${CMAKE_CURRENT_BINARY_DIR}/visual-regression-summary.json")
    set_tests_properties(
        AzureRender.VisualRegression
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 900
            LABELS "gpu"
            RUN_SERIAL TRUE)
    # The fixed per-material descriptor path must stay pixel-identical;
    # it is the fallback on devices without descriptor indexing.
    add_test(
        NAME AzureRender.VisualRegressionLegacyDescriptors
        COMMAND
            "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_visual_regression.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --tolerance strict
            "--renderer-arg=--qa-presentation" "--renderer-arg=showcase"
            "--renderer-arg=--disable-bindless"
            --output-dir "${CMAKE_CURRENT_BINARY_DIR}/visual-regression-legacy"
            --summary
                "${CMAKE_CURRENT_BINARY_DIR}/visual-regression-legacy-summary.json")
    set_tests_properties(
        AzureRender.VisualRegressionLegacyDescriptors
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 900
            LABELS "gpu"
            RUN_SERIAL TRUE)
endif()
if(WIN32)
    add_test(
        NAME AzureRender.BlackholeComputeGpu
        COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_blackhole_compute_smoke.ps1"
            -Executable "$<TARGET_FILE:AzureRender>"
            -OutputDirectory "${CMAKE_CURRENT_BINARY_DIR}/blackhole-compute-smoke")
    set_tests_properties(
        AzureRender.BlackholeComputeGpu
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 180
            LABELS "gpu"
            RUN_SERIAL TRUE)
    add_test(
        NAME AzureRender.CharacterIblComputeGpu
        COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_character_ibl_smoke.ps1"
            -Executable "$<TARGET_FILE:AzureRender>"
            -OutputDirectory "${CMAKE_CURRENT_BINARY_DIR}/character-ibl-smoke")
    set_tests_properties(
        AzureRender.CharacterIblComputeGpu
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 180
            LABELS "gpu"
            RUN_SERIAL TRUE)
    add_test(
        NAME AzureRender.CharacterSkinningComputeGpu
        COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_character_skinning_smoke.ps1"
            -Executable "$<TARGET_FILE:AzureRender>"
            -OutputDirectory "${CMAKE_CURRENT_BINARY_DIR}/character-skinning-smoke")
    set_tests_properties(
        AzureRender.CharacterSkinningComputeGpu
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 180
            LABELS "gpu"
            RUN_SERIAL TRUE)
endif()
if(WIN32 AND Python3_Interpreter_FOUND)
    add_test(NAME AzureRender.R4AcceptanceRules
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_r4_acceptance.py")
    add_test(NAME AzureEngine.PlayerCli
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_player_cli.py"
            --executable "$<TARGET_FILE:AzurePlayer>")
    add_test(NAME AzureRender.BlackholeOptimizationRules
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_blackhole_optimization.py")
    add_test(NAME AzureRender.R3Comparison
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_r3_comparison.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --output-dir "${CMAKE_CURRENT_BINARY_DIR}/r3-comparison"
            --frames 10 --instances 64)
    set_tests_properties(AzureRender.R3Comparison PROPERTIES
        TIMEOUT 900 LABELS "gpu" RUN_SERIAL TRUE)
    add_test(NAME AzureRender.R3TransparentComparison
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_r3_comparison.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --output-dir "${CMAKE_CURRENT_BINARY_DIR}/r3-transparent-comparison"
            --frames 10 --instances 16 --transparent-fixture)
    set_tests_properties(AzureRender.R3TransparentComparison PROPERTIES
        TIMEOUT 900 LABELS "gpu" RUN_SERIAL TRUE)
    add_test(NAME AzureRender.AuditRegressions
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_audit_regressions.py"
            --executable "$<TARGET_FILE:AzureRender>")
    set_tests_properties(AzureRender.AuditRegressions PROPERTIES
        TIMEOUT 90 LABELS "gpu" RUN_SERIAL TRUE)
    add_test(
        NAME AzureRender.VisualRegressionLegacySkinning
        COMMAND
            "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_visual_regression.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --tolerance strict
            "--renderer-arg=--qa-presentation" "--renderer-arg=showcase"
            "--renderer-arg=--disable-compute-skinning"
            --output-dir "${CMAKE_CURRENT_BINARY_DIR}/visual-regression-legacy-skinning"
            --summary
                "${CMAKE_CURRENT_BINARY_DIR}/visual-regression-legacy-skinning-summary.json")
    set_tests_properties(
        AzureRender.VisualRegressionLegacySkinning
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 900
            LABELS "gpu"
            RUN_SERIAL TRUE)
    add_test(
        NAME AzureRender.CharacterMorphComputeGpu
        COMMAND
            "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_morph_compute_regression.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --output-dir
                "${CMAKE_CURRENT_BINARY_DIR}/morph-compute-regression")
    set_tests_properties(
        AzureRender.CharacterMorphComputeGpu
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 180
            LABELS "gpu"
            RUN_SERIAL TRUE)
    add_test(
        NAME AzureRender.ClusteredLightingGpu
        COMMAND
            "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_clustered_lighting_smoke.py"
            --executable "$<TARGET_FILE:AzureRender>"
            --output-dir
                "${CMAKE_CURRENT_BINARY_DIR}/clustered-lighting-smoke")
    set_tests_properties(
        AzureRender.ClusteredLightingGpu
        PROPERTIES
            SKIP_RETURN_CODE 2
            TIMEOUT 180
            LABELS "gpu"
            RUN_SERIAL TRUE)
endif()
add_test(
    NAME AzureRender.ReleaseGateMissingBuild
    COMMAND "${CMAKE_COMMAND}"
        -DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}/missing-release-gate-build
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/run_release_gate.cmake)
set_tests_properties(
    AzureRender.ReleaseGateMissingBuild PROPERTIES WILL_FAIL TRUE)
add_test(
    NAME AzureRender.InstallManifestRoundTrip
    COMMAND "${CMAKE_COMMAND}"
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_install_manifest_roundtrip.cmake)

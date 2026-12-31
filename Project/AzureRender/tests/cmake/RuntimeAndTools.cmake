if(WIN32 AND TARGET azure_imgui)
    add_executable(AzureWindowDisplayTests tests/WindowDisplayTests.cpp)
    target_link_libraries(AzureWindowDisplayTests PRIVATE AzurePlatform azure_imgui)
    add_test(NAME AzurePlatform.WindowDisplay COMMAND AzureWindowDisplayTests)
    set_tests_properties(AzurePlatform.WindowDisplay PROPERTIES LABELS "native-ui" RUN_SERIAL TRUE TIMEOUT 60)
endif()

add_executable(AzureObservationTests tests/ObservationTests.cpp)
target_link_libraries(AzureObservationTests PRIVATE AzureValidation)
add_test(NAME AzureEngine.Observation COMMAND AzureObservationTests)
add_executable(AzureEditServiceTests tests/EditServiceTests.cpp)
target_link_libraries(AzureEditServiceTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.EditService COMMAND AzureEditServiceTests)
add_executable(AzureStudioLightLibraryTests tests/StudioLightLibraryTests.cpp)
target_link_libraries(AzureStudioLightLibraryTests PRIVATE AzureEditor)
if(TARGET imgui::imgui)
    target_compile_definitions(AzureStudioLightLibraryTests PRIVATE AZURERENDER_HAS_IMGUI=1)
endif()
add_test(NAME AzureEditor.StudioLightLibrary COMMAND AzureStudioLightLibraryTests)
add_test(NAME AzureRender.StudioWorldGpu COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/strands/studio_world.py" "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureRender.StudioWorldGpu PROPERTIES LABELS "gpu" RUN_SERIAL TRUE TIMEOUT 140)

add_executable(AzureEditTransactionTests tests/EditTransactionTests.cpp)
target_link_libraries(AzureEditTransactionTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.EditTransaction COMMAND AzureEditTransactionTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay")
add_executable(AzureSystemCompositionTests tests/SystemCompositionTests.cpp)
target_link_libraries(AzureSystemCompositionTests PRIVATE AzureProjectRuntime AzureExploration)
target_compile_definitions(AzureSystemCompositionTests PRIVATE AZURE_OCEAN_PROJECT="${CMAKE_CURRENT_SOURCE_DIR}/projects/OceanCloudsMesh" AZURE_INSPECTOR_PROJECT="${CMAKE_CURRENT_SOURCE_DIR}/assets_public/scene_inspector")
add_test(NAME AzureEngine.SystemComposition COMMAND AzureSystemCompositionTests)
add_executable(AzureRuntimeServiceTests tests/runtime/RuntimeServiceTests.cpp)
target_link_libraries(AzureRuntimeServiceTests PRIVATE AzureRuntime)
add_test(NAME AzureRuntime.Services COMMAND AzureRuntimeServiceTests)
add_executable(AzureSurfaceTraversalTests tests/granular/SurfaceTraversalTests.cpp)
target_link_libraries(AzureSurfaceTraversalTests PRIVATE AzureGameplay)
add_test(NAME AzureEngine.SurfaceTraversal COMMAND AzureSurfaceTraversalTests)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME AzureEngine.SceneInspectorHost COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_scene_inspector_host.py"
    --editor $<TARGET_FILE:AzureRender> --player $<TARGET_FILE:AzurePlayer>
    --project "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/scene_inspector/project.azureproject")
set_tests_properties(AzureEngine.SceneInspectorHost PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 180)
add_executable(AzureModuleAssemblyTests tests/ModuleAssemblyTests.cpp)
target_link_libraries(AzureModuleAssemblyTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.ModuleAssembly COMMAND AzureModuleAssemblyTests)
add_executable(AzureComponentRegistryTests tests/ComponentRegistryTests.cpp)
target_link_libraries(AzureComponentRegistryTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.ComponentRegistry COMMAND AzureComponentRegistryTests)
set(AZURE_TOOL_METADATA "${AZURE_GENERATED_DIR}/fixtures/GeneratedToolRegistry.hpp")
add_custom_command(OUTPUT "${AZURE_TOOL_METADATA}"
    COMMAND AzureMetaGen "${AZURE_TOOL_METADATA}" tests/MetadataFixture.hpp
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS AzureMetaGen tests/MetadataFixture.hpp VERBATIM)
add_executable(AzureMetadataGenerationTests tests/MetadataGenerationTests.cpp "${AZURE_TOOL_METADATA}")
target_include_directories(AzureMetadataGenerationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(AzureMetadataGenerationTests PRIVATE AzureReflection)
add_test(NAME AzureEngine.MetadataGeneration COMMAND AzureMetadataGenerationTests)
add_executable(AzureRegisteredComponentWorkflowTests tests/RegisteredComponentWorkflowTests.cpp)
target_link_libraries(AzureRegisteredComponentWorkflowTests PRIVATE AzureEditor)
add_test(NAME AzureEngine.RegisteredComponentWorkflow COMMAND AzureRegisteredComponentWorkflowTests)
add_executable(AzureObjectShadowTests tests/ObjectShadowTests.cpp)
target_link_libraries(AzureObjectShadowTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ObjectShadow COMMAND AzureObjectShadowTests)
add_executable(AzureObjectShadowAtlasTests tests/ObjectShadowAtlasTests.cpp)
target_link_libraries(AzureObjectShadowAtlasTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ObjectShadowAtlas COMMAND AzureObjectShadowAtlasTests)
add_executable(AzureObjectShadowRecordingTests tests/ObjectShadowRecordingTests.cpp)
target_link_libraries(AzureObjectShadowRecordingTests PRIVATE AzureSceneRenderers)
target_compile_definitions(AzureObjectShadowRecordingTests PRIVATE AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(AzureObjectShadowRecordingTests AzureRenderShaders)
add_test(NAME AzureRender.ObjectShadowRecording COMMAND AzureObjectShadowRecordingTests "${SHADER_BINARY_DIR}")
add_executable(AzureObjectShadowDocumentTests tests/ObjectShadowDocumentTests.cpp)
target_link_libraries(AzureObjectShadowDocumentTests PRIVATE AzureEditor)
add_test(NAME AzureEngine.ObjectShadowDocument COMMAND AzureObjectShadowDocumentTests)
# Exercise an independent component with the normal editor startup and no optional plugins.
azure_editor_application(AzureRegisteredComponentHost)
target_sources(AzureRegisteredComponentHost PRIVATE tests/RegisterHostExtension.cpp)
azure_link_plugins(AzureRegisteredComponentHost Editor)
azure_link_plugins(AzureRegisteredComponentHost Runtime)
add_dependencies(AzureRegisteredComponentHost AzureRenderShaders)
add_test(NAME AzureEngine.RegisteredComponentHost COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_registered_component_host.py"
    --executable $<TARGET_FILE:AzureRegisteredComponentHost>
    --project "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/project.azureproject")
set_tests_properties(AzureEngine.RegisteredComponentHost PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_test(NAME AzureEngine.ModuleBoundaryFixtures COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_module_boundaries.py")
add_test(NAME AzureEngine.ModuleBoundaries COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/maintenance/check_module_boundaries.py"
    --source "${CMAKE_CURRENT_SOURCE_DIR}" --build-dir "${CMAKE_CURRENT_BINARY_DIR}")
add_executable(AzureGameUiRendererTests tests/GameUiRendererTests.cpp)
target_link_libraries(AzureGameUiRendererTests PRIVATE AzureRenderCore RmlUi::RmlUi)
add_dependencies(AzureGameUiRendererTests AzureRenderShaders)
add_test(NAME AzureEngine.GameUiRenderer COMMAND AzureGameUiRendererTests "${SHADER_BINARY_DIR}")
add_executable(AzureGameUiTests tests/GameUiTests.cpp)
target_link_libraries(AzureGameUiTests PRIVATE AzureRuntime RmlUi::RmlUi)
add_test(NAME AzureEngine.GameUi COMMAND AzureGameUiTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/assets/hud.rml" "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/fonts/LatoLatin-Regular.ttf")
add_executable(AzureEditorWorkspaceTests tests/EditorWorkspaceTests.cpp)
target_link_libraries(AzureEditorWorkspaceTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.Workspace COMMAND AzureEditorWorkspaceTests)
add_executable(AzureRenderGraphViewTests tests/RenderGraphViewTests.cpp)
target_link_libraries(AzureRenderGraphViewTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.RenderGraphView COMMAND AzureRenderGraphViewTests)
add_executable(AzureRenderTelemetryTests tests/RenderTelemetryTests.cpp)
target_link_libraries(AzureRenderTelemetryTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.RenderTelemetry COMMAND AzureRenderTelemetryTests)
add_executable(AzureEditorWorkflowTests tests/EditorWorkflowTests.cpp)
target_link_libraries(AzureEditorWorkflowTests PRIVATE AzureEditor)
add_test(NAME AzureEngine.EditorWorkflow COMMAND AzureEditorWorkflowTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay")
add_executable(AzurePosePostProcessTests tests/PosePostProcessTests.cpp)
target_link_libraries(AzurePosePostProcessTests PRIVATE AzureRuntime ozz::ozz_animation)
add_test(NAME AzureEngine.PosePostProcess COMMAND AzurePosePostProcessTests)

add_executable(AzureAnimationGraphTests tests/AnimationGraphTests.cpp)
target_link_libraries(AzureAnimationGraphTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.AnimationGraph COMMAND AzureAnimationGraphTests)
add_subdirectory(tools/animation_continuity)

add_executable(AzurePresentationRuntimeTests tests/PresentationRuntimeTests.cpp)
target_link_libraries(AzurePresentationRuntimeTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.PresentationRuntime COMMAND AzurePresentationRuntimeTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/project.azureproject")
add_executable(AzureSpeechInterruptionTests tests/SpeechInterruptionTests.cpp)
target_link_libraries(AzureSpeechInterruptionTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.SpeechInterruption COMMAND AzureSpeechInterruptionTests
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/project.azureproject")
add_executable(AzureGameplayPresentationTests tests/GameplayPresentationTests.cpp)
target_link_libraries(AzureGameplayPresentationTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.GameplayPresentation COMMAND AzureGameplayPresentationTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/assets/portal.wav")
add_test(NAME AzureEngine.LayeredRigPresentation COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/importers/unity/test_layered_presentation.py"
    --tester "$<TARGET_FILE:AzureGameplayPresentationTests>")
add_executable(AzureScriptRuntimeTests tests/ScriptRuntimeTests.cpp)
add_executable(AzureResourceFrameTraceTests tests/ResourceFrameTraceTests.cpp)
target_link_libraries(AzureResourceFrameTraceTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.ResourceFrameTrace COMMAND AzureResourceFrameTraceTests)
add_executable(AzureScriptBackendContractTests tests/ScriptBackendContractTests.cpp)
target_link_libraries(AzureScriptBackendContractTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.ScriptBackendContract COMMAND AzureScriptBackendContractTests)
add_executable(AzureScriptInteropTests tests/ScriptInteropTests.cpp)
target_link_libraries(AzureScriptInteropTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.ScriptInterop COMMAND AzureScriptInteropTests)
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    # Development-only Roslyn component. It is never copied into a game package.
    set(AZURE_SCRIPT_COMPILER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/scripting/dotnet/compiler")
    set(AZURE_SCRIPT_COMPILER_DLL "${AZURE_MANAGED_OUTPUT}/compiler/Azure.ScriptCompiler.dll")
    file(GLOB AZURE_SCRIPT_COMPILER_INPUTS CONFIGURE_DEPENDS "${AZURE_SCRIPT_COMPILER_SOURCE}/*.cs")
    add_custom_command(OUTPUT "${AZURE_SCRIPT_COMPILER_DLL}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${AZURE_MANAGED_OUTPUT}/compiler"
        BYPRODUCTS "${AZURE_MANAGED_OUTPUT}/compiler/Microsoft.CodeAnalysis.dll"
                   "${AZURE_MANAGED_OUTPUT}/compiler/Microsoft.CodeAnalysis.CSharp.dll"
                   "${AZURE_MANAGED_OUTPUT}/compiler/Azure.ScriptCompiler.deps.json"
        COMMAND "${AZURE_DOTNET_EXECUTABLE}" build "${AZURE_SCRIPT_COMPILER_SOURCE}/Azure.ScriptCompiler.csproj"
            -c "$<CONFIG>" -o "${AZURE_MANAGED_OUTPUT}/compiler"
            --artifacts-path "${AZURE_MANAGED_OUTPUT}/artifacts/authoring" --nologo --disable-build-servers
            "-flp:LogFile=${AZURE_MANAGED_OUTPUT}/compiler/Azure.ScriptCompiler.errors;ErrorsOnly;Encoding=UTF-8"
        DEPENDS ${AZURE_SCRIPT_COMPILER_INPUTS} "${AZURE_SCRIPT_COMPILER_SOURCE}/Azure.ScriptCompiler.csproj"
        VERBATIM)
    add_custom_target(AzureManagedDevelopmentCompiler DEPENDS "${AZURE_SCRIPT_COMPILER_DLL}")
    add_executable(AzureManagedBuildTests tests/scripting/ManagedBuildTests.cpp)
    target_link_libraries(AzureManagedBuildTests PRIVATE AzureProjectRuntime AzureManagedScripting)
    add_dependencies(AzureManagedBuildTests AzureManagedDevelopmentCompiler)
    set(AZURE_MANAGED_BUILD_TEST "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_managed_build.py")
    add_test(NAME AzureEngine.ManagedBuild.coreclr COMMAND "${Python3_EXECUTABLE}" -B "${AZURE_MANAGED_BUILD_TEST}"
        --tester "$<TARGET_FILE:AzureManagedBuildTests>" --artifacts "${AZURE_MANAGED_OUTPUT}/coreclr"
        --compiler "${AZURE_SCRIPT_COMPILER_DLL}")
    set_tests_properties(AzureEngine.ManagedBuild.coreclr PROPERTIES LABELS script TIMEOUT 90)
    add_executable(AzureManagedEditorBuildTests tests/scripting/ManagedEditorBuildTests.cpp)
    target_link_libraries(AzureManagedEditorBuildTests PRIVATE AzureEditor AzureManagedScripting)
    add_dependencies(AzureManagedEditorBuildTests AzureManagedDevelopmentCompiler)
    add_test(NAME AzureEditor.ManagedBuild.coreclr COMMAND "${Python3_EXECUTABLE}" -B "${AZURE_MANAGED_BUILD_TEST}"
        --tester "$<TARGET_FILE:AzureManagedEditorBuildTests>" --artifacts "${AZURE_MANAGED_OUTPUT}/coreclr"
        --compiler "${AZURE_SCRIPT_COMPILER_DLL}" --sdk "${AZURE_DOTNET_EXECUTABLE}")
    set_tests_properties(AzureEditor.ManagedBuild.coreclr PROPERTIES LABELS script TIMEOUT 90)
    add_executable(AzureManagedModuleTests tests/ManagedModuleTests.cpp)
    target_link_libraries(AzureManagedModuleTests PRIVATE AzureProjectRuntime AzureManagedScripting)
    foreach(AZURE_BACKEND coreclr nativeaot)
        add_test(NAME AzureEngine.ManagedModule.${AZURE_BACKEND} COMMAND AzureManagedModuleTests "${AZURE_BACKEND}" "${AZURE_MANAGED_OUTPUT}/${AZURE_BACKEND}")
    endforeach()
    add_executable(AzureManagedScriptRuntimeTests tests/ManagedScriptRuntimeTests.cpp)
    target_link_libraries(AzureManagedScriptRuntimeTests PRIVATE AzureProjectRuntime)
    foreach(AZURE_BACKEND coreclr nativeaot)
        add_test(NAME AzureEngine.ManagedRuntime.${AZURE_BACKEND} COMMAND AzureManagedScriptRuntimeTests "${AZURE_BACKEND}" "${AZURE_MANAGED_OUTPUT}/${AZURE_BACKEND}")
    endforeach()
    add_test(NAME AzureEngine.ScriptBackendParity.lua COMMAND AzureManagedScriptRuntimeTests lua "${AZURE_MANAGED_OUTPUT}/coreclr")
    foreach(AZURE_BACKEND coreclr nativeaot)
        add_test(NAME AzureEngine.ManagedWorkflows.${AZURE_BACKEND} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_managed_workflows.py" --build-dir "${CMAKE_BINARY_DIR}"
            --backend "${AZURE_BACKEND}" --configuration "$<CONFIG>" --evidence "${CMAKE_BINARY_DIR}/managed-workflows/${AZURE_BACKEND}")
        set_tests_properties(AzureEngine.ManagedWorkflows.${AZURE_BACKEND} PROPERTIES LABELS "gpu;script" RUN_SERIAL TRUE TIMEOUT 600)
    endforeach()
endif()
target_link_libraries(AzureScriptRuntimeTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.ScriptRuntime COMMAND AzureScriptRuntimeTests "${CMAKE_CURRENT_SOURCE_DIR}/examples/npr-room")
add_executable(AzurePropEventTrackTests tests/PropEventTrackTests.cpp)
target_link_libraries(AzurePropEventTrackTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.PropEventTrack COMMAND AzurePropEventTrackTests
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/scene_inspector/assets/prop-event-track.lua"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/scene_inspector/assets/cube.gltf")
add_executable(AzurePhysicsInputTests tests/PhysicsInputTests.cpp)
add_executable(AzureThirdPersonTests tests/ThirdPersonTests.cpp)
target_link_libraries(AzureThirdPersonTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.ThirdPerson COMMAND AzureThirdPersonTests)
add_test(NAME AzureTools.ThirdPersonCameraTrajectory
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_third_person_camera_trajectory.py")
add_executable(AzureLocomotionTests tests/LocomotionTests.cpp)
target_link_libraries(AzureLocomotionTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.Locomotion COMMAND AzureLocomotionTests)
add_executable(AzureInteractionTests tests/InteractionTests.cpp)
target_link_libraries(AzureInteractionTests PRIVATE AzureProjectRuntime AzureExploration)
add_test(NAME AzureEngine.Interaction COMMAND AzureInteractionTests)
add_executable(AzureScriptEntityTests tests/ScriptEntityTests.cpp)
target_link_libraries(AzureScriptEntityTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.ScriptEntities COMMAND AzureScriptEntityTests)
include("${CMAKE_CURRENT_LIST_DIR}/CharacterFixtures.cmake")
add_test(NAME AzureTools.CharacterSamples COMMAND "${Python3_EXECUTABLE}"
    -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_character_samples.py")
add_executable(AzurePlayableQuestTests tests/PlayableQuestTests.cpp)
target_link_libraries(AzurePlayableQuestTests PRIVATE AzureProjectRuntime AzureExploration)
target_compile_definitions(AzurePlayableQuestTests PRIVATE AZURE_QUEST_PROJECT="${AZURE_EXPLORATION_FIXTURE}")
add_test(NAME AzureEngine.PlayableQuest COMMAND AzurePlayableQuestTests)
add_executable(AzureBrowRegionTests tests/BrowRegionTests.cpp)
add_executable(AzureLocomotionBlendTests tests/LocomotionBlendTests.cpp)
target_include_directories(AzureLocomotionBlendTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureLocomotionBlendTests PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME AzureEngine.LocomotionBlend COMMAND AzureLocomotionBlendTests)

add_executable(AzureAnimationPoseTests tests/AnimationPoseTests.cpp)
target_include_directories(AzureAnimationPoseTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureAnimationPoseTests PRIVATE AzureRenderCore ozz::ozz_animation)
add_test(NAME AzureRender.AnimationPose COMMAND AzureAnimationPoseTests)
add_test(NAME AzureRender.PropHingePlayer
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_prop_hinge_player.py"
        --probe $<TARGET_FILE:AzureAnimationPoseTests> --player $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureRender.PropHingePlayer PROPERTIES TIMEOUT 300 LABELS "gpu" RUN_SERIAL TRUE)
add_executable(AzureThirdPersonGroundingProbe tools/measure_third_person_grounding.cpp)
target_link_libraries(AzureThirdPersonGroundingProbe PRIVATE AzureRenderCore AzureRuntime)
add_executable(AzureNodeOpacityTests tests/NodeOpacityTests.cpp)
target_include_directories(AzureNodeOpacityTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureNodeOpacityTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.NodeOpacity COMMAND AzureNodeOpacityTests)
add_executable(AzureMorphTargetTests tests/MorphTargetTests.cpp)
target_link_libraries(AzureMorphTargetTests PRIVATE AzureRenderCore)
add_test(NAME AzureAssets.MorphTargets COMMAND AzureMorphTargetTests)
add_executable(AzureStableDepthOrderTests tests/StableDepthOrderTests.cpp)
target_include_directories(AzureStableDepthOrderTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.StableDepthOrder COMMAND AzureStableDepthOrderTests)
add_executable(AzureAnimationCurveTests tests/AnimationCurveTests.cpp)
target_link_libraries(AzureAnimationCurveTests PRIVATE AzureRenderCore)
target_include_directories(AzureAnimationCurveTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME AzureRender.AnimationCurve COMMAND AzureAnimationCurveTests)
add_executable(AzureExpressionPoseTests tests/ExpressionPoseTests.cpp)
target_link_libraries(AzureExpressionPoseTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ExpressionPose COMMAND AzureExpressionPoseTests)
add_executable(AzureSceneImportTests tests/SceneImportTests.cpp)
target_link_libraries(AzureSceneImportTests PRIVATE AzureEditor)
add_test(NAME AzureAssets.SceneImport COMMAND AzureSceneImportTests "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/resource_validation/mechanical_panel.gltf")
add_test(NAME AzureEditor.SceneImportWorkflow COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_scene_import_workflow.py" --executable "$<TARGET_FILE:AzureSceneImportTests>")
target_include_directories(AzureBrowRegionTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(AzureBrowRegionTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.BrowRegions COMMAND AzureBrowRegionTests)
target_link_libraries(AzurePhysicsInputTests PRIVATE AzureProjectRuntime)
add_test(NAME AzureEngine.PhysicsInput COMMAND AzurePhysicsInputTests)
add_executable(AzureAssetLevelTests tests/AssetLevelTests.cpp)
add_executable(AzureAssetSourceCacheTests tests/AssetSourceCacheTests.cpp)
target_link_libraries(AzureAssetSourceCacheTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.AssetSourceCache COMMAND AzureAssetSourceCacheTests)
target_link_libraries(AzureAssetLevelTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.AssetLevel COMMAND AzureAssetLevelTests)
add_executable(AzureParticleEmitterTests tests/ParticleEmitterTests.cpp)
target_link_libraries(AzureParticleEmitterTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.ParticleEmitter COMMAND AzureParticleEmitterTests)
add_executable(AzureProjectStartupTests tests/ProjectStartupTests.cpp)
target_link_libraries(AzureProjectStartupTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.ProjectStartup COMMAND AzureProjectStartupTests)
add_executable(AzureLevelRefreshRetirementTests tests/LevelRefreshRetirementTests.cpp)
target_link_libraries(AzureLevelRefreshRetirementTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.LevelRefreshRetirement COMMAND AzureLevelRefreshRetirementTests)
set_tests_properties(AzureEngine.LevelRefreshRetirement PROPERTIES TIMEOUT 30)
add_executable(AzureAssetDependencyIndexTests tests/AssetDependencyIndexTests.cpp)
target_link_libraries(AzureAssetDependencyIndexTests PRIVATE AzureRuntime)
if(WIN32)
    target_link_libraries(AzureAssetDependencyIndexTests PRIVATE Psapi)
endif()
add_test(NAME AzureEngine.AssetDependencyIndex COMMAND AzureAssetDependencyIndexTests
    "${CMAKE_CURRENT_SOURCE_DIR}/build/runs/asset-dependency-index-tests")
add_test(NAME AzureEngine.AssetDependencyIndex.Contracts COMMAND AzureAssetDependencyIndexTests
    --contracts-only "${CMAKE_CURRENT_SOURCE_DIR}/build/runs/asset-dependency-index-tests")
add_executable(AzureReflectionTests tests/ReflectionTests.cpp)
target_link_libraries(AzureReflectionTests PRIVATE AzureReflection)
add_test(NAME AzureEngine.Reflection COMMAND AzureReflectionTests)
add_executable(AzureSceneVisibilityTests tests/SceneVisibilityTests.cpp)
target_link_libraries(AzureSceneVisibilityTests PRIVATE AzureRuntime)
add_test(NAME AzureRender.SceneVisibility COMMAND AzureSceneVisibilityTests
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/exploration/assets/cube.gltf")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME AzureEngine.RepositoryAudit COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_repository_audit.py")
add_test(NAME AzureRender.SceneVisibilityGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_scene_visibility_gpu.py" --executable "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureRender.SceneVisibilityGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 300)
add_test(NAME AzureRender.NativeLightingPipelineGpu COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/importers/unity/studio/pipeline_gpu.py" --player "$<TARGET_FILE:AzurePlayer>"
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureRender.NativeLightingPipelineGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 300)
add_test(NAME AzureRender.ImportedMaterialStencilGpu COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/importers/unity/studio/stencil_gpu.py" --player "$<TARGET_FILE:AzurePlayer>"
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureRender.ImportedMaterialStencilGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 180)
add_test(NAME AzureEngine.PublicGait COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_public_gait.py")
add_test(NAME AzureEngine.LocomotionPlayer COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_locomotion_direction.py" --player "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureEngine.LocomotionPlayer PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 300)
add_test(NAME AzureEngine.LocomotionBlendGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/locomotion_blend_lab.py" --player "$<TARGET_FILE:AzurePlayer>")
set_tests_properties(AzureEngine.LocomotionBlendGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 360)
add_test(NAME AzureEngine.AnimationRetarget COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_animation_retarget.py")
add_test(NAME AzureEngine.AnimationReplayChecks COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_animation_replay_checks.py")
add_test(NAME AzureEngine.SourceSkinRestore COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_skin_restore.py")
add_test(NAME AzureEngine.GamePackageRules COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_game_package_rules.py")
if(WIN32)
    add_test(NAME AzureEditor.WorkbenchPackageRules COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_workbench_package.py")
endif()
add_test(NAME AzureEngine.PlayableDeliveryRules COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_playable_delivery_rules.py")
include("${CMAKE_CURRENT_LIST_DIR}/GamePackage.cmake")
azure_register_game_package()
add_test(NAME AzureEngine.BuildConfiguration COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_build_configuration.py")
if(WIN32)
    add_test(NAME AzureTools.ManagedWorkflowCleanup COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_managed_workflow_cleanup.py")
endif()
add_test(NAME AzureTools.ShaderArithmeticOrder COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_shader_arithmetic_order.py")
set_tests_properties(AzureTools.ShaderArithmeticOrder PROPERTIES TIMEOUT 30)
add_test(NAME AzureEngine.BuildProvenance COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_build_provenance.py")
if(WIN32)
    add_test(NAME AzureTools.NativeWindow COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_native_window.py")
endif()
add_test(NAME AzureEngine.CharacterIntake COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_character_intake.py")
add_test(NAME AzureEngine.CharacterPreparation COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_character_preparation.py")
if(WIN32)
    if(TARGET imgui::imgui)
        add_test(NAME AzureEditor.StudioLightPanelGpu COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_studio_light_panel.py" "$<TARGET_FILE:AzureRender>")
        set_tests_properties(AzureEditor.StudioLightPanelGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 140)
    endif()
    add_test(NAME AzureEditor.WorkspaceGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_editor_workspace.py" --executable $<TARGET_FILE:AzureRender>)
    set_tests_properties(AzureEditor.WorkspaceGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
endif()
add_test(NAME AzureEngine.MaterialFixtureGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_fixture.py" --executable $<TARGET_FILE:AzureRender> --asset "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/third_person/material_fixture.gltf")
add_test(NAME AzureEngine.IndependentAnimationGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_independent_animation_gpu.py" --executable $<TARGET_FILE:AzurePlayer>)
add_test(NAME AzureEngine.NodeOpacityGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_node_opacity_gpu.py" --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.NodeOpacityGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.MaterialShadowCoverageGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_shadow_coverage_gpu.py" --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.MaterialShadowCoverageGpu PROPERTIES TIMEOUT 300 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.SilhouetteCoverageGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_silhouette_coverage_gpu.py" --executable $<TARGET_FILE:AzurePlayer> --run)
set_tests_properties(AzureEngine.SilhouetteCoverageGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.UnlitSurfaceGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_unlit_surface_gpu.py" --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.UnlitSurfaceGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.MaterialRadianceGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_radiance_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.MaterialRadianceGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
function(add_material_lighting_gpu name group)
    add_test(NAME "${name}" COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_lighting_gpu.py"
        --executable $<TARGET_FILE:AzurePlayer> --group "${group}"
        --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
    set_tests_properties("${name}" PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
endfunction()
add_material_lighting_gpu(AzureEngine.MaterialLightingGpu generic-environment)
add_material_lighting_gpu(AzureEngine.MaterialLightingGpu.Fabric fabric-environment)
add_material_lighting_gpu(AzureEngine.MaterialLightingGpu.ObjectShadow object-shadow)
function(add_npr_ramp_composition_gpu name material_class)
    add_test(NAME "${name}" COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_npr_ramp_composition_gpu.py"
        --executable $<TARGET_FILE:AzurePlayer> --material-class "${material_class}"
        --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
    set_tests_properties("${name}" PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
endfunction()
add_npr_ramp_composition_gpu(AzureEngine.NprRampCompositionGpu generic)
add_npr_ramp_composition_gpu(AzureEngine.NprRampCompositionGpu.Fabric fabric)
add_test(NAME AzureEngine.MaterialDisplayGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_display_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.MaterialDisplayGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.UnlitTextureLayersGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_unlit_texture_layers_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.UnlitTextureLayersGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.MaterialOverlaysGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_overlays_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.MaterialOverlaysGpu PROPERTIES TIMEOUT 300 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.BlendDepthGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_blend_depth_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.BlendDepthGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.OpaqueSurfaceOverlaysGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_opaque_surface_overlays_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.OpaqueSurfaceOverlaysGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.OpaqueSurfaceOverlaysMsaaGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_opaque_surface_overlays_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --anti-aliasing 4 --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.OpaqueSurfaceOverlaysMsaaGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.FaceMaskedRimGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_face_masked_rim_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.FaceMaskedRimGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.FaceMaskedRimMsaaGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_face_masked_rim_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --anti-aliasing 4 --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.FaceMaskedRimMsaaGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ViewFogGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_view_fog_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.ViewFogGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.SceneFogGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_scene_fog_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.SceneFogGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ViewFogMultisampleGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_view_fog_msaa_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.ViewFogMultisampleGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.VertexColorGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_vertex_color_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.VertexColorGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.UnlitViewCoverageGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_vertex_color_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --case view-coverage --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.UnlitViewCoverageGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.UnlitCoverageLayerGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_vertex_color_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --case coverage-layer --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.UnlitCoverageLayerGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.UnlitUvDistortionGpu COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_vertex_color_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --case uv-distortion --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.UnlitUvDistortionGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.SceneRefractionGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_scene_refraction_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.SceneRefractionGpu PROPERTIES TIMEOUT 300 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.DualFaceSdfGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_dual_face_sdf_gpu.py" --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.DualFaceSdfGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.SceneCharacterGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_scene_character_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.SceneCharacterGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.CharacterProbeGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_character_probe_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.CharacterProbeGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.EyeSurfaceGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_eye_surface_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>
    --fixtures "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/eye_radial_surface"
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.EyeSurfaceGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.EyeNprGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_eye_npr_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.EyeNprGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ProjectedSurfaceGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_projected_surface_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>)
add_test(NAME AzureEngine.ProjectedSurfaceMultisampleGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_projected_surface_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --quality multisample)
add_test(NAME AzureEngine.ProjectedSurfaceSupersampleGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_projected_surface_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --quality supersample)
set_tests_properties(AzureEngine.ProjectedSurfaceGpu AzureEngine.ProjectedSurfaceMultisampleGpu AzureEngine.ProjectedSurfaceSupersampleGpu PROPERTIES TIMEOUT 600 LABELS gpu RUN_SERIAL TRUE)
add_test(NAME AzureEngine.OutlineProjectionGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_outline_projection_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.OutlineProjectionGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.CubeProbeGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_cube_probe_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.CubeProbeGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ReflectionLodGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/native_render/reflection_lod_lab.py"
    --player $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.ReflectionLodGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.EnvironmentSpecularGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_environment_specular_gpu.py"
    --group global --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.EnvironmentSpecularGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.EnvironmentSpecularGpu.Local COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_environment_specular_gpu.py"
    --group local --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.EnvironmentSpecularGpu.Local PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.EnvironmentSpecularGpu.Compatibility COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_environment_specular_gpu.py"
    --group compatibility --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.EnvironmentSpecularGpu.Compatibility PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ScreenSpaceReflectionGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_screen_space_reflections_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer>
    --suite extended --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.ScreenSpaceReflectionGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ProjectedScreenReflectionGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_projected_scene_reflections.py"
    --executable $<TARGET_FILE:AzurePlayer>
    --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
set_tests_properties(AzureEngine.ProjectedScreenReflectionGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureTools.CubemapEnvironment COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_cubemap_environment.py")
add_test(NAME AzureEngine.ProjectedHairGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_projected_hair_gpu.py"
    --executable "$<TARGET_FILE:AzurePlayer>$<$<CONFIG:Debug>:;--require-validation>" COMMAND_EXPAND_LISTS)
add_test(NAME AzureEngine.ProjectedHairSurfaceGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_projected_hair_surface_gpu.py"
    --executable "$<TARGET_FILE:AzurePlayer>$<$<CONFIG:Debug>:;--require-validation>" COMMAND_EXPAND_LISTS)
set_tests_properties(AzureEngine.ProjectedHairGpu AzureEngine.ProjectedHairSurfaceGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.MaterialCompositeGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_composite_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>")
add_test(NAME AzureEngine.MaterialCompositeMsaaGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_composite_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>" --receiver-msaa-only)
add_test(NAME AzureEngine.MaterialCompositeNearestDepthGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_composite_gpu.py"
    --executable $<TARGET_FILE:AzurePlayer> --expected-validation "$<IF:$<CONFIG:Debug>,enabled,disabled>" --nearest-depth-only)
set_tests_properties(AzureEngine.MaterialCompositeGpu AzureEngine.MaterialCompositeMsaaGpu
    AzureEngine.MaterialCompositeNearestDepthGpu PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.ThirdPersonPlayer COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_third_person_player.py" --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.IndependentAnimationGpu AzureEngine.ThirdPersonPlayer PROPERTIES TIMEOUT 300 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.PlayablePlayer COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_playable_player.py" --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.PlayablePlayer PROPERTIES TIMEOUT 600 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.OptionalRuntimeTrace COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_optional_runtime_trace.py" --player $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.OptionalRuntimeTrace PROPERTIES TIMEOUT 180 LABELS "gpu" RUN_SERIAL TRUE)
add_test(NAME AzureEngine.RuntimeSpawnGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_runtime_spawn_gpu.py" --executable $<TARGET_FILE:AzurePlayer>)
set_tests_properties(AzureEngine.RuntimeSpawnGpu PROPERTIES TIMEOUT 300 LABELS "gpu" RUN_SERIAL TRUE)
set_tests_properties(AzureEngine.MaterialFixtureGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 240)
add_test(NAME AzureEngine.PresentationGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_game_presentation.py" --executable $<TARGET_FILE:AzurePlayer> --project "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/project.azureproject")
set_tests_properties(AzureEngine.PresentationGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 180)
add_test(NAME AzureEngine.ScreenNoiseGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_screen_noise_player.py"
    --player $<TARGET_FILE:AzurePlayer> --resource-root "${CMAKE_CURRENT_BINARY_DIR}")
set_tests_properties(AzureEngine.ScreenNoiseGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 420)
add_test(NAME AzureEngine.EditorHost COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_editor_workflow.py" --executable $<TARGET_FILE:AzureRender> --project "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay/project.azureproject")
add_test(NAME AzureEngine.EditorPlayable COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_editor_playable.py" --executable $<TARGET_FILE:AzureRender>)
set_tests_properties(AzureEngine.EditorPlayable PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 240)
set_tests_properties(AzureEngine.EditorHost PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
add_test(NAME AzureEngine.MetaGenerator COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_metagen.py" $<TARGET_FILE:AzureMetaGen>)
add_test(NAME AzureEngine.LevelPlayer COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_level_player.py" $<TARGET_FILE:AzurePlayer>)
add_test(NAME AzureEngine.PhysicsPlayer COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_physics_player.py" $<TARGET_FILE:AzurePlayer>)
add_test(NAME AzureEngine.ScriptPlayer COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_script_player.py" $<TARGET_FILE:AzurePlayer> "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/gameplay")
set_tests_properties(AzureEngine.LevelPlayer AzureEngine.ScriptPlayer AzureEngine.PhysicsPlayer
    PROPERTIES LABELS gpu RUN_SERIAL TRUE)
add_executable(AzureProjectTests tests/ProjectTests.cpp)
add_executable(AzureProjectReferenceViewsTests tests/ProjectReferenceViewsTests.cpp)
add_executable(AzureReferenceCameraSelectionTests tests/ReferenceCameraSelectionTests.cpp)
add_executable(AzureReferenceCameraMacroTests tests/ReferenceCameraMacroTests.cpp)
add_executable(AzureComputedMaterialViewTests tests/ComputedMaterialViewTests.cpp)
target_link_libraries(AzureComputedMaterialViewTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ComputedMaterialView COMMAND AzureComputedMaterialViewTests)
add_executable(AzureComputedMaterialDepthPolicyRecordingTests tests/ComputedMaterialDepthPolicyRecordingTests.cpp)
target_link_libraries(AzureComputedMaterialDepthPolicyRecordingTests PRIVATE AzureSceneRenderers)
target_compile_definitions(AzureComputedMaterialDepthPolicyRecordingTests PRIVATE
    AZURERENDER_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    AZURE_TEST_COMPUTED_MATERIAL_VIEW=$<BOOL:${AZURE_COMPUTED_MATERIAL_VIEW_ALL_PROGRAMS}>
    AZURE_TEST_BOUNDED_COMPUTED_MATERIAL_VIEW=$<BOOL:${AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS}>)
add_dependencies(AzureComputedMaterialDepthPolicyRecordingTests AzureRenderShaders)
if(MSVC)
    target_link_options(AzureComputedMaterialDepthPolicyRecordingTests PRIVATE /INCREMENTAL:NO "$<$<CONFIG:Debug>:/DEBUG:NONE>" "$<$<CONFIG:Debug>:/OPT:NOREF>" "$<$<CONFIG:Debug>:/OPT:NOICF>")
endif()
add_test(NAME AzureRender.ComputedMaterialDepthPolicyRecording COMMAND AzureComputedMaterialDepthPolicyRecordingTests "${SHADER_BINARY_DIR}" "${CMAKE_BINARY_DIR}/test-artifacts/computed-depth-policy")
set_tests_properties(AzureRender.ComputedMaterialDepthPolicyRecording PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 60)
target_link_libraries(AzureReferenceCameraMacroTests PRIVATE AzureRenderCore)
add_test(NAME AzureRender.ReferenceCameraMacro COMMAND AzureReferenceCameraMacroTests)
target_link_libraries(AzureReferenceCameraSelectionTests PRIVATE AzureRuntime)
if(MSVC)
    target_link_options(AzureReferenceCameraSelectionTests PRIVATE /INCREMENTAL:NO "$<$<CONFIG:Debug>:/DEBUG:NONE>")
endif()
add_test(NAME AzureRuntime.ReferenceCameraSelection COMMAND AzureReferenceCameraSelectionTests)
target_link_libraries(AzureProjectReferenceViewsTests PRIVATE AzureRuntime)
if(MSVC)
    # These CPU contract fixtures retain Debug compilation, assertions,
    # runtime and linker retention while omitting rebuildable link symbols.
    foreach(AZURE_REFERENCE_CPU_TARGET IN ITEMS AzureCameraSystemTests AzureComponentRegistryTests AzureProjectReferenceViewsTests AzureReferenceCameraSelectionTests AzureReferenceCameraMacroTests)
        target_link_options(${AZURE_REFERENCE_CPU_TARGET} PRIVATE "$<$<CONFIG:Debug>:/DEBUG:NONE>" "$<$<CONFIG:Debug>:/OPT:NOREF>" "$<$<CONFIG:Debug>:/OPT:NOICF>")
    endforeach()
endif()
add_test(NAME AzureEngine.ProjectReferenceViews COMMAND AzureProjectReferenceViewsTests)
target_link_libraries(AzureProjectTests PRIVATE AzureRuntime)
add_test(NAME AzureEngine.Project COMMAND AzureProjectTests)
add_executable(AzureProjectSaveStoreTests tests/ProjectSaveStoreTests.cpp)
add_executable(AzureMediaLibraryTests tests/MediaLibraryTests.cpp)
add_executable(AzureLocalMediaServiceTests tests/LocalMediaServiceTests.cpp)
target_link_libraries(AzureLocalMediaServiceTests PRIVATE AzurePlayerHost)
add_test(NAME AzureEngine.LocalMediaService COMMAND AzureLocalMediaServiceTests "${CMAKE_CURRENT_BINARY_DIR}/local-media-service-tests")
set_tests_properties(AzureEngine.LocalMediaService PROPERTIES TIMEOUT 45)
target_link_libraries(AzureMediaLibraryTests PRIVATE AzureRuntime AzureNativeArguments AzureNativeProcess)
add_test(NAME AzureEngine.MediaLibrary COMMAND AzureMediaLibraryTests "${CMAKE_CURRENT_BINARY_DIR}/media-library-tests")
set_tests_properties(AzureEngine.MediaLibrary PROPERTIES TIMEOUT 45)
target_link_libraries(AzureProjectSaveStoreTests PRIVATE AzureRuntime AzureNativeArguments AzureNativeProcess)
add_executable(AzureFileLockTests tests/FileLockTests.cpp)
target_link_libraries(AzureFileLockTests PRIVATE AzureFoundation)
add_test(NAME AzureFoundation.FileLock COMMAND AzureFileLockTests "${CMAKE_CURRENT_BINARY_DIR}/file-lock-tests")
set_tests_properties(AzureFoundation.FileLock PROPERTIES TIMEOUT 30)
add_test(NAME AzureEngine.ProjectSaveStore COMMAND AzureProjectSaveStoreTests "${CMAKE_CURRENT_BINARY_DIR}/project-save-tests")

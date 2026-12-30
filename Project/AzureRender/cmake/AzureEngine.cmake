set(SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(SHADER_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
include(cmake/AzureCharacterPrograms.cmake)
include(cmake/AzureShaderPrograms.cmake)
include(cmake/AzureShaderModules.cmake)

# Engine targets expose explicit ownership and dependency boundaries.
add_library(AzureBuildOptions INTERFACE)
target_include_directories(AzureBuildOptions INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(AzureBuildOptions INTERFACE GLFW_INCLUDE_VULKAN
    AZURERENDER_VERSION="${PROJECT_VERSION}-rc1"
    $<$<CONFIG:Debug>:AZURERENDER_ENABLE_VALIDATION=1>)
if(MSVC)
    target_compile_options(AzureBuildOptions INTERFACE /W4 /WX /permissive- /wd4127 /wd4456 /wd4996)
else()
    target_compile_options(AzureBuildOptions INTERFACE -Wall -Wextra -Wpedantic -Werror -Wno-missing-field-initializers)
endif()
find_package(Threads REQUIRED)
add_library(AzureFoundation STATIC
    src/foundation/FileLock.cpp
    src/foundation/ImmutableBytes.cpp
    src/foundation/SettingRegistry.cpp
    src/diagnostics/RuntimeDiagnostics.cpp
    src/resources/ResourceLocator.cpp
)
target_link_libraries(AzureFoundation PUBLIC AzureBuildOptions nlohmann_json::nlohmann_json)
target_link_libraries(AzureFoundation PUBLIC Threads::Threads)
target_link_libraries(AzureFoundation PRIVATE zstd::libzstd)
target_compile_definitions(AzureFoundation PRIVATE AZURERENDER_DEVELOPMENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")

add_library(AzureNativeArguments STATIC src/platform/NativeArguments.cpp)
target_link_libraries(AzureNativeArguments PUBLIC AzureBuildOptions)
add_library(AzureNativeProcess STATIC src/platform/ProcessRunner.cpp)
target_link_libraries(AzureNativeProcess PUBLIC AzureBuildOptions)
if(WIN32)
    target_link_libraries(AzureNativeArguments PRIVATE shell32)
    target_sources(AzureNativeProcess PRIVATE src/platform/WindowsProcess.cpp)
endif()
add_library(AzurePlatform STATIC
    src/platform/GlfwFrontend.cpp
    src/platform/PathSelection.cpp
    src/platform/PathCollection.cpp
)
target_link_libraries(AzurePlatform PUBLIC AzureFoundation AzureNativeArguments Vulkan::Vulkan glfw)
if(WIN32)
    target_link_libraries(AzurePlatform PRIVATE ole32 shell32 uuid comctl32)
endif()

add_library(AzureDevtools STATIC src/devtools/ShaderHotReloader.cpp src/devtools/ShaderCompileJob.cpp)
target_link_libraries(AzureDevtools PUBLIC AzureBuildOptions
    PRIVATE AzureNativeProcess Threads::Threads nlohmann_json::nlohmann_json)
add_library(AzureProcedural STATIC src/assets/generators/ScadGenerator.cpp src/assets/generators/GeometryCompilerAdapter.cpp src/assets/generators/ProceduralGltfWriter.cpp src/assets/generators/RigTextGenerator.cpp)
target_link_libraries(AzureProcedural PUBLIC AzureAssets PRIVATE manifold::manifold)
add_library(AzureGeometryProcess STATIC src/devtools/GeometryProcessCompiler.cpp)
target_link_libraries(AzureGeometryProcess PUBLIC AzureProcedural PRIVATE AzureNativeProcess)
add_executable(AzureGeometryCompiler tools/procedural/main.cpp)
add_executable(AzureMaterialValidator tools/MaterialValidator.cpp)
target_link_libraries(AzureMaterialValidator PRIVATE AzureAssets)
target_link_libraries(AzureGeometryCompiler PRIVATE AzureProcedural)
add_library(AzureAI STATIC src/ai/ModelClient.cpp src/ai/ModelProcess.cpp)
target_link_libraries(AzureAI PUBLIC AzureFoundation PRIVATE AzureNativeProcess)
add_subdirectory(src/rhi)
add_subdirectory(src/render/graph)
add_subdirectory(examples/render-graph)

include(src/assets/AssetTargets.cmake)
include(src/extensions/SceneSettingsTargets.cmake)
include(src/render/RenderCoreSources.cmake)
include(src/scenes/SceneRendererTargets.cmake)

add_executable(AzureMetaGen tools/metagen/main.cpp)
set(AZURE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(AZURE_REFLECTION_OUTPUT "${AZURE_GENERATED_DIR}/reflection/GeneratedRegistry.hpp")
set(AZURE_COMPONENT_OUTPUT "${AZURE_GENERATED_DIR}/runtime/GeneratedComponents.hpp")
add_custom_command(OUTPUT "${AZURE_REFLECTION_OUTPUT}" "${AZURE_COMPONENT_OUTPUT}"
    COMMAND AzureMetaGen "${AZURE_REFLECTION_OUTPUT}" ecs/Components.hpp ecs/GameComponents.hpp ecs/CameraComponents.hpp ecs/ReferenceCameraComponents.hpp ecs/ObjectShadow.hpp ecs/AudioMix.hpp --components-output "${AZURE_COMPONENT_OUTPUT}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/src"
    DEPENDS AzureMetaGen src/ecs/Components.hpp src/ecs/GameComponents.hpp src/ecs/CameraComponents.hpp src/ecs/ReferenceCameraComponents.hpp src/ecs/ObjectShadow.hpp src/ecs/AudioMix.hpp
    VERBATIM)
add_library(AzureReflection STATIC src/reflection/Registry.cpp "${AZURE_REFLECTION_OUTPUT}")
target_include_directories(AzureReflection PUBLIC "${AZURE_GENERATED_DIR}")
target_link_libraries(AzureReflection PUBLIC AzureFoundation nlohmann_json::nlohmann_json)

add_library(AzureRuntime STATIC
    src/assets/scene/SceneExchange.cpp
    src/assets/scene/SceneExchange.hpp
    src/runtime/MaterialDocument.cpp
    src/runtime/ScriptRuntimeRegistry.cpp
    src/runtime/EngineSettings.cpp
    src/runtime/ObservationRegistry.cpp
    src/runtime/ModuleAssembly.cpp
    src/runtime/ComponentRegistry.cpp
    src/runtime/RuntimeComponentRegistry.cpp
    src/runtime/RenderComponentRegistration.cpp
    src/runtime/VolumeComponents.cpp
    src/runtime/SystemRegistry.cpp
    "${AZURE_COMPONENT_OUTPUT}"
    src/runtime/SceneDocument.cpp
    src/runtime/StudioLightLibrary.cpp
    src/runtime/SceneRenderSnapshot.cpp
    src/runtime/RuntimeRenderSnapshotCache.cpp
    src/runtime/Project.cpp
    src/runtime/ProjectSaveStore.cpp
    src/runtime/MediaLibrary.cpp
    src/runtime/ProjectReferenceViews.cpp
    src/runtime/AssetDatabase.cpp
    src/runtime/ScreenEffects.cpp
    src/runtime/CameraTargetViews.cpp
    src/runtime/ScenePlaybackBridge.cpp
    src/runtime/AssetSourceCache.cpp
    src/runtime/AssetGeneration.cpp
    src/runtime/Level.cpp
    src/runtime/LightingVariants.cpp
    src/runtime/Prefab.cpp
    src/runtime/LevelSession.cpp
    src/runtime/PhysicsWorld.cpp
    src/runtime/physics/PhysicsShapeFactory.cpp
    src/runtime/camera/GameCameraService.cpp
    src/runtime/camera/CameraRegistry.cpp
    src/runtime/camera/ViewportCameraSource.cpp
    src/runtime/GameRuntime.cpp
    src/runtime/GameRuntimeInterpolation.cpp
    src/runtime/GameRuntimeServices.cpp
    src/runtime/InteractionRuntime.cpp
    src/runtime/RuntimeServiceRegistry.cpp
    src/runtime/SessionCalendar.cpp
    src/runtime/physics/PhysicsService.cpp
    src/runtime/camera/CameraService.cpp
    src/runtime/PreviousTransformSnapshot.cpp
    src/runtime/GameUi.cpp
    src/runtime/UiCaption.cpp
    src/runtime/VideoPlayback.cpp
    src/runtime/AnimationStateMachine.cpp
    src/animation/AnimationGraph.cpp
    src/animation/PoseInertializer.cpp
    src/animation/BlendSpace.cpp
    src/animation/PosePostProcessStack.cpp
    src/runtime/RuntimeFootPlant.cpp
    src/runtime/FootPlantConstraints.cpp
    src/runtime/FootPlantSwing.cpp
    src/runtime/PresentationAudio.cpp
    src/runtime/PresentationRuntime.cpp
    src/runtime/AudioRuntime.cpp
)
target_link_libraries(AzureRuntime PUBLIC AzureRenderCore AzureAssetFormats AzureReflection Jolt::Jolt RmlUi::RmlUi)
target_link_libraries(AzureRuntime PRIVATE ozz::ozz_animation ozz::ozz_base)
target_link_libraries(AzureRuntime PRIVATE zstd::libzstd)
target_include_directories(AzureRuntime SYSTEM PRIVATE ${MINIAUDIO_INCLUDE_DIR})
if(WIN32)
    target_link_libraries(AzureRuntime PRIVATE winmm ole32 uuid mfplat mfreadwrite mfuuid)
endif()

add_custom_target(AzureScriptBindingCheck
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/generate_script_bindings.py" --check
    VERBATIM)
add_library(AzureScriptingHost STATIC
    src/scripting/BindingDescriptor.cpp
    src/scripting/ScriptBindingHost.cpp
    src/scripting/ScriptHostSession.cpp
    src/scripting/ScriptDatasets.cpp
)
target_link_libraries(AzureScriptingHost PUBLIC AzureRuntime)
add_dependencies(AzureScriptingHost AzureScriptBindingCheck)
option(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE "Enable trusted managed scripting prototypes" OFF)
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    if(NOT WIN32)
        message(FATAL_ERROR "Managed scripting prototype currently supports Windows x64")
    endif()
    find_program(AZURE_DOTNET_EXECUTABLE dotnet REQUIRED)
    file(GLOB_RECURSE AZURE_MANAGED_INPUTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.cs" "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.json" "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.csproj")
    set(AZURE_MANAGED_OUTPUT "${CMAKE_BINARY_DIR}/managed")
    add_custom_command(OUTPUT "${AZURE_MANAGED_OUTPUT}/complete.stamp"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/build_managed_scripts.py"
                --output "${AZURE_MANAGED_OUTPUT}" --dotnet "${AZURE_DOTNET_EXECUTABLE}"
        DEPENDS ${AZURE_MANAGED_INPUTS} schemas/script_bindings.json tools/cli/release/build_managed_scripts.py
        VERBATIM)
    add_custom_target(AzureManagedArtifacts DEPENDS "${AZURE_MANAGED_OUTPUT}/complete.stamp")
    add_library(AzureManagedScripting STATIC src/scripting/dotnet/ManagedModule.cpp src/scripting/dotnet/ManagedScriptRuntime.cpp src/scripting/dotnet/ManagedScriptingModule.cpp)
    target_link_libraries(AzureManagedScripting PUBLIC AzureScriptingHost)
    add_dependencies(AzureManagedScripting AzureManagedArtifacts)
endif()
add_library(AzureLuaScripting STATIC src/scripting/lua/ScriptRuntime.cpp src/scripting/lua/LuaScriptingModule.cpp)
target_link_libraries(AzureLuaScripting PUBLIC AzureScriptingHost PRIVATE sol2::sol2 ${LUA_LIBRARIES})
target_include_directories(AzureLuaScripting PRIVATE ${LUA_INCLUDE_DIR})

add_library(AzureGameplay STATIC
    src/gameplay/CharacterMovementSystem.cpp
    src/gameplay/SurfaceTraversalSystem.cpp
    src/gameplay/CameraFollowSystem.cpp
    src/gameplay/LocomotionSystem.cpp
    src/gameplay/TetherSystem.cpp
    src/gameplay/ViewportPointerSystem.cpp
    src/gameplay/SharedSystems.cpp)
target_link_libraries(AzureGameplay PUBLIC AzureRuntime)
add_library(AzureValidation STATIC src/validation/ValidationService.cpp src/validation/ValidationTransport.cpp)
target_link_libraries(AzureValidation PUBLIC AzureRuntime)
if(WIN32)
    target_link_libraries(AzureValidation PRIVATE ws2_32)
endif()

add_executable(AzureOzzBake EXCLUDE_FROM_ALL tools/animation/AzureOzzBake.cpp)
target_link_libraries(AzureOzzBake PRIVATE AzureAssets ozz::ozz_animation_offline)

add_executable(AzurePanelContactTool EXCLUDE_FROM_ALL tools/cloth/PanelTool.cpp)
target_include_directories(AzurePanelContactTool PRIVATE src)
target_compile_features(AzurePanelContactTool PRIVATE cxx_std_17)

add_executable(AzureAssetExchange tools/asset-exchange/main.cpp)
target_link_libraries(AzureAssetExchange PRIVATE AzureAssetFormats AzureNativeArguments)

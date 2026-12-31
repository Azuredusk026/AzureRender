# The same optional shader switches apply to the renderer and its program builders.
set(AZURE_CHARACTER_SOURCES
    src/scenes/CharacterPreview.cpp
    src/scenes/CharacterLoad.cpp
    src/scenes/mesh/MeshAssetLoader.cpp
    src/scenes/mesh/MeshViewTargets.cpp
    src/scenes/CharacterSceneRenderer.cpp
    src/scenes/mesh/MeshCapture.cpp
    src/scenes/CharacterFrame.cpp
    src/scenes/CharacterInstances.cpp
    src/scenes/CharacterOutlineFeature.cpp
    src/scenes/mesh/LocalLighting.cpp
    src/scenes/CharacterSkinning.cpp
    src/scenes/mesh/GeometryPasses.cpp
    src/scenes/mesh/MotionPasses.cpp
    src/scenes/CharacterGraph.cpp
    src/scenes/mesh/SurfacePreparation.cpp
    src/scenes/mesh/SurfaceInputs.cpp
    src/scenes/mesh/SurfaceSnapshot.cpp
    src/scenes/mesh/SurfaceDraws.cpp
    src/scenes/mesh/DepthOnlyFeature.cpp
    src/scenes/mesh/StaticSurfaceDraws.cpp
    src/scenes/CharacterReflectionFeature.cpp
    src/scenes/mesh/PlanarReflection.cpp
    src/scenes/CharacterShadowFeature.cpp
    src/scenes/mesh/ShadowCascades.cpp
    src/scenes/mesh/ObjectShadowBindings.cpp
    src/scenes/CharacterRecording.cpp
    src/scenes/CharacterTextures.cpp
    src/scenes/mesh/EnvironmentPrefilter.cpp
    src/scenes/mesh/MeshEnvironment.cpp
    src/scenes/CharacterResources.cpp
    src/scenes/mesh/MaterialFallbacks.cpp
    src/scenes/mesh/ViewParameters.cpp
    src/scenes/mesh/ScreenTraceParameters.cpp
    src/scenes/mesh/MaterialParameters.cpp
    src/scenes/mesh/MeshUniformBuffers.cpp
    src/scenes/CharacterAttachments.cpp
    src/scenes/CharacterDepth.cpp
    src/scenes/CharacterLighting.cpp
    src/scenes/CharacterDraws.cpp
    src/scenes/CharacterPipelines.cpp)
set(AZURE_CHARACTER_PROGRAM_PASSES
    src/render/scene_passes/SceneMaterialSampling.cpp
    src/render/scene_passes/ScenePipelineRegistry.cpp
    src/render/scene_passes/SceneSurfacePipelines.cpp
    src/render/scene_passes/SceneComputedMaterialView.cpp)
set(AZURE_CHARACTER_PROGRAM_SOURCES ${AZURE_CHARACTER_SOURCES} ${AZURE_CHARACTER_PROGRAM_PASSES})

option(AZURE_ENABLE_BATCHED_SHADOW_BOUNDS "Enable eight-tile shadow workgroups" ON)
set_property(SOURCE ${AZURE_CHARACTER_PROGRAM_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS "$<$<BOOL:${AZURE_ENABLE_BATCHED_SHADOW_BOUNDS}>:AZURE_BATCHED_SHADOW_BOUNDS=1>")
if(MSVC)
    # Debug symbols can exceed the standard COFF section index in these translation units.
    set_property(SOURCE ${AZURE_CHARACTER_SOURCES} APPEND PROPERTY
        COMPILE_OPTIONS "$<$<CONFIG:Debug>:/bigobj>")
endif()
option(AZURE_ENABLE_SURFACE_RADIANCE_REUSE "Enable experimental same-frame surface-radiance reuse" OFF)
option(AZURE_ENABLE_SHADOW_HISTORY "Enable experimental temporal shadow visibility history" OFF)
if(AZURE_ENABLE_SHADOW_HISTORY AND AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    message(FATAL_ERROR "Shadow history and surface radiance require independent qualification")
endif()
option(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS "Enable intrusive radiance consumption counters" OFF)
option(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION "Enable experimental validated radiance consumer selection" OFF)
if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION AND NOT AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    message(FATAL_ERROR "Radiance frame selection requires AZURE_ENABLE_SURFACE_RADIANCE_REUSE")
endif()
if(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS AND NOT AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    message(FATAL_ERROR "Radiance diagnostics require AZURE_ENABLE_SURFACE_RADIANCE_REUSE")
endif()
set_property(SOURCE ${AZURE_CHARACTER_PROGRAM_SOURCES} src/app/AzureRenderApp.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS "$<$<BOOL:${AZURE_ENABLE_SURFACE_RADIANCE_REUSE}>:AZURE_SURFACE_RADIANCE_PROGRAMS=1>"
    "$<$<BOOL:${AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS}>:AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1>"
    "$<$<BOOL:${AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION}>:AZURE_SURFACE_RADIANCE_FRAME_SELECTION=1>"
    "$<$<BOOL:${AZURE_ENABLE_SHADOW_HISTORY}>:AZURE_SHADOW_HISTORY_PROGRAMS=1>")
option(AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION "Enable experimental default-isolation material specialization" OFF)
option(AZURE_ENABLE_COMPUTED_MATERIAL_VIEW "Build experimental same-frame material view variants" OFF)
set(AZURE_COMPUTED_MATERIAL_VIEW_PROFILE "clipmap-probe-field-object-shadows" CACHE STRING "Computed material view shader profile")
set_property(CACHE AZURE_COMPUTED_MATERIAL_VIEW_PROFILE PROPERTY STRINGS all clipmap-probe-field-object-shadows)
if(NOT AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "all"
    AND NOT AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "clipmap-probe-field-object-shadows")
    message(FATAL_ERROR "Unsupported computed material view profile: ${AZURE_COMPUTED_MATERIAL_VIEW_PROFILE}")
endif()
set(AZURE_COMPUTED_MATERIAL_VIEW_AVAILABLE OFF)
set(AZURE_COMPUTED_MATERIAL_VIEW_ALL_PROGRAMS OFF)
set(AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS OFF)
if(AZURE_ENABLE_COMPUTED_MATERIAL_VIEW AND NOT AZURE_ENABLE_SURFACE_RADIANCE_REUSE
    AND NOT AZURE_ENABLE_SHADOW_HISTORY AND NOT AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION)
    set(AZURE_COMPUTED_MATERIAL_VIEW_AVAILABLE ON)
    set_property(SOURCE ${AZURE_CHARACTER_PROGRAM_SOURCES} src/app/AzureRenderApp.cpp src/app/AzureRenderDevice.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS=1)
    if(AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "clipmap-probe-field-object-shadows")
        set(AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS ON)
        set_property(SOURCE ${AZURE_CHARACTER_PROGRAM_SOURCES} APPEND PROPERTY
            COMPILE_DEFINITIONS AZURE_COMPUTED_MATERIAL_VIEW_CLIPMAP_PROBE_FIELD_OBJECT_SHADOWS=1)
    else()
        set(AZURE_COMPUTED_MATERIAL_VIEW_ALL_PROGRAMS ON)
    endif()
endif()

add_library(AzureRenderCore STATIC
    src/render/GpuStableKeySort.cpp
    src/render/GpuConservativeOcclusion.cpp
    src/render/GpuPredicateDrawSelection.cpp
    src/render/DepthPrepassSplit.cpp
    src/render/GpuTransparentIndexSort.cpp
    src/render/ScreenObjectVisibility.cpp
    src/render/ReferenceDepth.cpp
    src/render/ColorGradingLut.cpp
    src/render/ColorGradingLutGpu.cpp
    src/render/FullscreenTriangle.cpp
    src/render/ScreenBlackoutGpu.cpp
    src/render/ScreenEffectGpu.cpp
    src/render/ReflectionSpatialFilter.cpp
    src/render/ReflectionSignalPyramid.cpp
    src/render/DepthPyramid.cpp
    src/render/ReflectionRay.cpp
    src/render/ProjectedReflectionRay.cpp
    src/render/ProjectedReflectionCamera.cpp
    src/render/ProjectedReflectionPreparation.cpp
    src/render/ProjectedScreenReflectionGpu.cpp
    src/render/ReflectionTemporal.cpp
    src/render/ReflectionReprojection.cpp
    src/render/ScreenReflectionGpu.cpp
    src/diagnostics/GpuCapabilityReport.cpp
    src/render/ResourceAccessProfile.cpp
    src/render/VisibilityPrototype.cpp
    src/render/RendererCore.cpp
    src/render/GameUiRenderer.cpp
    src/render/Renderer2D.cpp
    src/render/RenderViewService.cpp
    src/render/RenderViewOutput.cpp
    src/render/SpatialAntiAliasing.cpp
    src/render/RenderSettings.cpp
    src/render/EnvironmentAsset.cpp
    src/render/FogTransport.cpp
    src/render/AerialFog.cpp
    src/render/AnalyticFog.cpp
    src/render/FogVolumeData.cpp
    src/render/GeneratedHeightFogGpu.cpp
    src/render/FogViewProjection.cpp
    src/render/ViewFogBinding.cpp
    src/render/ViewFogBindingJson.cpp
    src/render/ReferenceCameraViewJson.cpp
    src/render/ViewFogGpu.cpp
    src/render/EnvironmentCubeTexture.cpp
    src/render/ComputePass.cpp
    src/render/SampledTextureCache.cpp
    src/render/OutlineProjectionResources.cpp
    src/render/MotionPoseData.cpp
    src/render/SurfaceRadianceCache.cpp
    src/render/ShadowHistoryCache.cpp
    src/render/MotionVectorPass.cpp
    src/render/SceneMultisampling.cpp
    src/render/TemporalReconstruction.cpp
    src/render/MotionVectorTarget.cpp
    src/render/scene_passes/SceneSurfaceOverlays.cpp
    src/render/scene_passes/SceneDescriptorBindings.cpp
    src/render/scene_passes/SceneDescriptorWriter.cpp
    src/render/scene_passes/ScenePipelineRegistry.cpp
    src/render/scene_passes/ScenePipelineResources.cpp
    src/render/scene_passes/SceneOutlinePass.cpp
    src/render/scene_passes/SceneReferenceDepthPass.cpp
    src/render/scene_passes/SceneOcclusionPass.cpp
    src/render/scene_passes/SceneMotionPass.cpp
    src/render/scene_passes/SceneDiagnostics.cpp
    src/render/scene_passes/ScenePlaybackBridge.cpp
    src/render/scene_passes/SceneRadianceSelection.cpp
    src/render/scene_passes/SceneMaterialTable.cpp
    src/render/scene_passes/SceneMeshStore.cpp
    src/render/scene_passes/SceneMaterialSampling.cpp
    src/render/scene_passes/SceneComputedMaterialView.cpp
    src/render/scene_passes/SceneMaterialUv.cpp
    src/render/pathtracing/TraceScene.cpp
    src/render/sky/SkyPass.cpp
)
target_link_libraries(AzureRenderCore
    PUBLIC AzureGraph AzureRhi AzureAssets AzureSceneSettings RmlUi::RmlUi
    PRIVATE OpenEXR::OpenEXR)
target_include_directories(AzureRenderCore PRIVATE "${STB_INCLUDE_DIR}")
if(AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION)
    target_compile_definitions(AzureRenderCore PRIVATE AZURE_DEFAULT_ISOLATION_VARIANTS=1)
endif()

# Sampling policies use the same optional material and radiance programs as the scene.
get_source_file_property(azure_scene_definitions src/scenes/CharacterSceneRenderer.cpp COMPILE_DEFINITIONS)
if(azure_scene_definitions)
    set_property(SOURCE src/render/scene_passes/SceneMaterialSampling.cpp
        src/render/scene_passes/ScenePipelineRegistry.cpp
        src/render/scene_passes/SceneComputedMaterialView.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS "${azure_scene_definitions}")
endif()
unset(azure_scene_definitions)

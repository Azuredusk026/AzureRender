# Hosts choose this catalog. Core passes and the runtime have no concrete renderer.
add_library(AzureSceneRenderers STATIC
    src/scenes/CharacterShadowFeature.cpp
    src/scenes/CharacterOutlineFeature.cpp
    src/scenes/CharacterFogFeature.cpp
    src/scenes/CharacterReflectionFeature.cpp
    src/scenes/CharacterSkinning.cpp
    src/scenes/CharacterSceneRenderer.cpp
    src/scenes/pathtracing/PathTracingSceneRenderer.cpp
    src/scenes/BlackholeSceneRenderer.cpp
    src/scenes/BuiltinRendererCatalog.cpp
    src/scenes/SampleSceneRenderer.cpp
    src/scenes/SampleRenderFeatures.cpp
)
target_link_libraries(AzureSceneRenderers PUBLIC AzureRenderCore)
target_include_directories(AzureSceneRenderers PRIVATE "${STB_INCLUDE_DIR}")

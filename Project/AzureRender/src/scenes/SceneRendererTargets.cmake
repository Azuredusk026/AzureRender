# Hosts choose this catalog. Core passes and the runtime have no concrete renderer.
add_library(AzureSceneRenderers STATIC
    src/scenes/CharacterShadowFeature.cpp
    src/scenes/CharacterOutlineFeature.cpp
    src/scenes/CharacterFogFeature.cpp
    src/scenes/CharacterReflectionFeature.cpp
    src/scenes/CharacterSkinning.cpp
    ${AZURE_CHARACTER_SOURCES}
    src/scenes/pathtracing/PathTracingSceneRenderer.cpp
    src/scenes/BuiltinRendererCatalog.cpp
    src/scenes/SampleSceneRenderer.cpp
    src/scenes/SampleRenderFeatures.cpp
)
if(AZURE_OMIT_BLACKHOLE_EXAMPLE)
    target_compile_definitions(AzureSceneRenderers PUBLIC AZURE_OMIT_BLACKHOLE_EXAMPLE=1)
else()
    target_sources(AzureSceneRenderers PRIVATE src/scenes/BlackholeSceneRenderer.cpp)
endif()
target_link_libraries(AzureSceneRenderers PUBLIC AzureRenderCore)
target_include_directories(AzureSceneRenderers PRIVATE "${STB_INCLUDE_DIR}")

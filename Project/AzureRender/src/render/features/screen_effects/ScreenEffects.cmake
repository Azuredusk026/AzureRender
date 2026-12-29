target_sources(AzureRenderCore PRIVATE
    src/render/features/screen_effects/DisplayBindings.cpp
    src/render/features/screen_effects/DisplayPipelines.cpp
    src/render/features/screen_effects/ScreenComposition.cpp)

if(BUILD_TESTING)
    add_executable(AzureScreenFeatureTests tests/render/ScreenFeatureTests.cpp)
    target_link_libraries(AzureScreenFeatureTests PRIVATE AzureRenderCore)
    add_test(NAME AzureRender.ScreenFeatures COMMAND AzureScreenFeatureTests
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/visual-novel/assets/sunset.azlut")
endif()

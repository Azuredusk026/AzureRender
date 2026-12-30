target_sources(AzureRenderCore PRIVATE
    src/render/features/bloom/BloomConfiguration.cpp
    src/render/features/bloom/BloomFeature.cpp
    src/render/features/bloom/ProgressiveBloom.cpp
    src/render/features/color_grading/SceneLinearPass.cpp
    src/render/features/screen_effects/DisplayBindings.cpp
    src/render/features/screen_effects/DisplayPipelines.cpp
    src/render/features/screen_effects/ScreenComposition.cpp
    src/render/features/screen_effects/ScreenFeatures.cpp
    src/render/features/screen_effects/ScreenEffectFeatures.cpp
    src/render/features/screen_effects/DisplayFeatures.cpp
    src/render/features/screen_effects/FrameHoldFeature.cpp
    src/render/features/screen_effects/SceneColorFeatures.cpp)

if(BUILD_TESTING)
    add_executable(AzureSceneGradeGpuTests tests/render/SceneGradeGpuTests.cpp)
    target_link_libraries(AzureSceneGradeGpuTests PRIVATE AzureRenderCore)
    add_dependencies(AzureSceneGradeGpuTests AzureRenderShaders)
    add_test(NAME AzureRender.SceneGradeGpu COMMAND AzureSceneGradeGpuTests "${SHADER_PROBE_DIR}/scene_grade_test.comp.spv")
    set_tests_properties(AzureRender.SceneGradeGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 30)

    add_executable(AzureScreenFeatureTests tests/render/ScreenFeatureTests.cpp)
    target_link_libraries(AzureScreenFeatureTests PRIVATE AzureRenderCore)
    add_dependencies(AzureScreenFeatureTests AzureRuntimeShaders)
    add_test(NAME AzureRender.ScreenFeatures COMMAND AzureScreenFeatureTests
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/visual-novel/assets/sunset.azlut" "${SHADER_BINARY_DIR}")
endif()

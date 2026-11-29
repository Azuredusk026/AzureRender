add_subdirectory(src/render/features/atmosphere)
add_subdirectory(src/render/features/ocean)
add_subdirectory(src/render/features/volumetric_clouds)

add_library(AzureRenderFeatures OBJECT
    "${CMAKE_CURRENT_LIST_DIR}/RenderPipeline.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../scenes/SampleRenderFeatures.cpp")

target_include_directories(AzureRenderFeatures PRIVATE "${CMAKE_CURRENT_LIST_DIR}/..")
target_link_libraries(AzureRenderFeatures PRIVATE AzureFoundation Vulkan::Vulkan nlohmann_json::nlohmann_json)
target_sources(AzureRenderCore PRIVATE $<TARGET_OBJECTS:AzureRenderFeatures>)

if(BUILD_TESTING)
    add_executable(AzureEnvironmentComponentTests tests/EnvironmentComponentTests.cpp)
    target_include_directories(AzureEnvironmentComponentTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/..")
    add_test(NAME AzureEngine.EnvironmentComponents COMMAND AzureEnvironmentComponentTests)
    add_subdirectory(tests/arch_reflection_history)
    add_executable(AzureRenderPipelineTests
        "${CMAKE_CURRENT_LIST_DIR}/../../tests/RenderPipelineTests.cpp")
    target_link_libraries(AzureRenderPipelineTests PRIVATE AzureRenderCore)
    add_dependencies(AzureRenderPipelineTests AzureRenderShaders)
    add_test(NAME AzureRender.Pipeline COMMAND AzureRenderPipelineTests "${SHADER_BINARY_DIR}")
endif()

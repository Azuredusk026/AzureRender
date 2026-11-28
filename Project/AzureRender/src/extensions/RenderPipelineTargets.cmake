target_sources(AzureRenderCore PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/RenderPipeline.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../scenes/SampleRenderFeatures.cpp")

if(BUILD_TESTING)
    add_executable(AzureRenderPipelineTests
        "${CMAKE_CURRENT_LIST_DIR}/../../tests/RenderPipelineTests.cpp")
    target_link_libraries(AzureRenderPipelineTests PRIVATE AzureRenderCore)
    add_dependencies(AzureRenderPipelineTests AzureRenderShaders)
    add_test(NAME AzureRender.Pipeline COMMAND AzureRenderPipelineTests "${SHADER_BINARY_DIR}")
endif()

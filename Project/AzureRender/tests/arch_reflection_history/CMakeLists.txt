if(BUILD_TESTING)
    add_executable(AzureRenderViewReflectionHistoryTests RenderViewReflectionHistoryTests.cpp)
    target_link_libraries(AzureRenderViewReflectionHistoryTests PRIVATE AzureSceneRenderers)
    add_dependencies(AzureRenderViewReflectionHistoryTests AzureRenderShaders)
    add_test(NAME AzureRender.ViewReflectionHistory
        COMMAND AzureRenderViewReflectionHistoryTests "${SHADER_BINARY_DIR}" "${CMAKE_CURRENT_LIST_DIR}/../..")
endif()

add_library(AzureGraph STATIC
    ../RenderGraph.cpp
    ../TransientResourcePool.cpp
)
target_include_directories(AzureGraph PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_link_libraries(AzureGraph PUBLIC AzureRhi)

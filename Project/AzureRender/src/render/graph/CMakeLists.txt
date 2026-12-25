add_library(AzureGraph STATIC
    ../RenderGraph.cpp
    ../TransientResourcePool.cpp
    RenderGraphGroups.cpp
    RenderGraphSchedule.cpp
    RenderGraphSnapshot.cpp
    RenderGraphSynchronization.cpp
)
target_link_libraries(AzureGraph PUBLIC AzureRhiContracts)

add_library(AzureNarrativeStages STATIC EXCLUDE_FROM_ALL
    src/plugins/narrative/stages/StageRig.cpp
    src/plugins/narrative/stages/StageMotion.cpp
    src/plugins/narrative/stages/Layered2DStageAdapter.cpp
    src/plugins/narrative/stages/Scene3DStageAdapter.cpp
    src/plugins/narrative/stages/OverlaySkin.cpp
)
target_link_libraries(AzureNarrativeStages PUBLIC AzureNarrative AzureRuntime)

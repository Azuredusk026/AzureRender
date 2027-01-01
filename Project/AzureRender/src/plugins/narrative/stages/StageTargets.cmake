add_library(AzureNarrativeStages STATIC EXCLUDE_FROM_ALL
    src/plugins/narrative/stages/StoryAsset.cpp
    src/plugins/narrative/stages/StoryDirectorPlayback.cpp
    src/plugins/narrative/stages/LayeredStory.cpp
    src/plugins/narrative/stages/LayeredProgram.cpp
    src/plugins/narrative/stages/LayeredStoryRules.cpp
    src/plugins/narrative/stages/LayeredSampling.cpp
    src/plugins/narrative/stages/LayeredTimeline.cpp
    src/plugins/narrative/stages/StoryLayout.cpp
    src/plugins/narrative/stages/StageRig.cpp
    src/plugins/narrative/stages/StageMotion.cpp
    src/plugins/narrative/stages/Layered2DStageAdapter.cpp
    src/plugins/narrative/stages/Scene3DStageAdapter.cpp
    src/plugins/narrative/stages/OverlaySkin.cpp
)
target_link_libraries(AzureNarrativeStages PUBLIC AzureNarrativeDocuments AzureRuntime)

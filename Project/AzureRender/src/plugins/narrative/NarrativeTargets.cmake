add_library(AzureNarrativeEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/narrative/NarrativePlugin.cpp
    src/plugins/narrative/NarrativeDocument.cpp
    src/plugins/narrative/panels/NarrativeWorkspace.cpp
    src/plugins/narrative/panels/NarrativeCanvas.cpp
    src/plugins/narrative/preview/SequenceOperations.cpp
    src/plugins/narrative/preview/SequenceWorkbench.cpp
    src/plugins/narrative/preview/StorySequencePreview.cpp
    src/plugins/narrative/preview/LayeredSequencePreview.cpp
    src/plugins/narrative/preview/SceneStagePreview.cpp
    src/plugins/narrative/authoring/StoryDocument.cpp
    src/plugins/narrative/authoring/StorySampling.cpp
    src/plugins/narrative/authoring/LayeredStory.cpp
    src/plugins/narrative/authoring/LayeredStoryRules.cpp
    src/plugins/narrative/authoring/LayeredSampling.cpp
    src/plugins/narrative/authoring/LayeredTimeline.cpp
    src/plugins/narrative/authoring/StoryLayout.cpp
    src/plugins/narrative/authoring/StoryLayoutPreview.cpp
    src/plugins/narrative/authoring/StoryTimeline.cpp
    src/plugins/narrative/authoring/TimelineAudition.cpp
    src/plugins/narrative/authoring/StoryAuthoring.cpp
    src/plugins/narrative/authoring/StoryChoices.cpp
    src/plugins/narrative/authoring/StoryCast.cpp
    src/plugins/narrative/authoring/StorySourceFiles.cpp
    src/plugins/narrative/authoring/StoryModules.cpp
    src/plugins/narrative/authoring/StoryFileTransaction.cpp
    src/plugins/narrative/authoring/StorySourceSession.cpp
    src/plugins/narrative/authoring/StoryDiagnostics.cpp
    src/plugins/narrative/authoring/StoryFlow.cpp
    src/plugins/narrative/authoring/StoryGameplay.cpp
    src/plugins/narrative/authoring/StoryResources.cpp
    src/plugins/narrative/authoring/StoryStrings.cpp
    src/plugins/narrative/authoring/StorySkinCheck.cpp
    src/plugins/narrative/authoring/StoryOperations.cpp
    src/plugins/narrative/authoring/StoryCommandEdits.cpp
    src/plugins/narrative/panels/StoryCommandPanel.cpp
    src/plugins/narrative/panels/StoryCommandWidgets.cpp
    src/plugins/narrative/panels/StoryGraphView.cpp
    src/plugins/narrative/panels/StoryGraphPanel.cpp
    src/plugins/narrative/panels/StoryChoicePanel.cpp
    src/plugins/narrative/panels/StoryVariablePanel.cpp
    src/plugins/narrative/panels/StoryCastPanel.cpp
    src/plugins/narrative/panels/StoryWritingPanel.cpp
    src/plugins/narrative/panels/StoryWritingTools.cpp
    src/plugins/narrative/panels/StoryLineInspector.cpp
    src/plugins/narrative/panels/StoryNodeEdit.cpp
    src/plugins/narrative/panels/LayeredLineInspector.cpp
    src/plugins/narrative/panels/StoryGraphPane.cpp
    src/plugins/narrative/panels/StoryTimelinePanel.cpp
    src/plugins/narrative/panels/StoryTimelineLanes.cpp
    src/plugins/narrative/panels/StoryHotspotPanel.cpp
    src/plugins/narrative/panels/StoryLayoutPanel.cpp
    src/plugins/narrative/panels/StoryLayoutOverlay.cpp
)
target_link_libraries(AzureNarrativeEditor PUBLIC AzureEditor AzureNarrativeStages)
target_compile_definitions(AzureNarrativeEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureNarrativeEditor Editor
    plugins/narrative/NarrativePlugin.hpp azurerender::narrative::registerPlugin)

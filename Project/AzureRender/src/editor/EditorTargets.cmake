add_library(AzureUi STATIC src/ui/localization/Localization.cpp src/ui/Widgets.cpp src/ui/Feedback.cpp src/ui/Containers.cpp src/ui/BrandMark.cpp src/ui/AppChrome.cpp)
target_link_libraries(AzureUi PUBLIC imgui::imgui)
target_sources(AzureUi PRIVATE src/ui/NodeGraphCanvas.cpp src/ui/TelemetryPlots.cpp src/ui/PreviewImage.cpp)
if(BUILD_TESTING)
    add_executable(AzureNodeGraphCanvasTests tests/NodeGraphCanvasTests.cpp)
    target_link_libraries(AzureNodeGraphCanvasTests PRIVATE AzureUi)
    add_test(NAME AzureUi.NodeGraphCanvas COMMAND AzureNodeGraphCanvasTests)
    add_executable(AzurePreviewImageTests tests/PreviewImageTests.cpp)
    target_link_libraries(AzurePreviewImageTests PRIVATE AzureUi)
    add_test(NAME AzureUi.PreviewImage COMMAND AzurePreviewImageTests)
endif()
target_include_directories(AzureUi PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_library(AzureEditor STATIC
    src/editor/scene/SceneImportService.cpp
    src/editor/documents/EditorDocumentManager.cpp
    src/editor/animation/AnimationPreviewService.cpp
    src/editor/animation/AnimationOperations.cpp
    src/editor/workbench/WorkbenchPresetService.cpp
    src/editor/workbench/WorkbenchPresetOperations.cpp
    src/editor/workbench/LayeredSequencePreview.cpp
    src/editor/workbench/WorkbenchPresetFiles.cpp
    src/editor/story/StoryDocument.cpp
    src/editor/story/StorySampling.cpp
    src/editor/story/StoryLayout.cpp
    src/editor/story/StoryLayoutPreview.cpp
    src/editor/story/StoryTimeline.cpp
    src/editor/story/TimelineAudition.cpp
    src/editor/story/StoryAuthoring.cpp
    src/editor/story/StoryChoices.cpp
    src/editor/story/StoryCast.cpp
    src/editor/story/StorySourceFiles.cpp
    src/editor/story/StoryModules.cpp
    src/editor/story/StoryFileTransaction.cpp
    src/editor/story/StorySourceSession.cpp
    src/editor/story/StoryDiagnostics.cpp
    src/editor/story/StoryFlow.cpp
    src/editor/story/StoryResources.cpp
    src/editor/story/StoryStrings.cpp
    src/editor/story/StorySkinCheck.cpp
    src/editor/story/StoryOperations.cpp
    src/editor/workbench/RenderTelemetry.cpp
    src/editor/workbench/RenderGraphOperations.cpp
    src/editor/workbench/RenderGraphView.cpp
    src/editor/panels/RenderGraphPanel.cpp
    src/editor/panels/WorkbenchPresetsPanel.cpp
    src/editor/panels/StoryGraphView.cpp
    src/editor/panels/StoryGraphPanel.cpp
    src/editor/panels/StoryChoicePanel.cpp
    src/editor/panels/StoryVariablePanel.cpp
    src/editor/panels/StoryCastPanel.cpp
    src/editor/panels/StoryWritingPanel.cpp
    src/editor/panels/StoryTimelinePanel.cpp
    src/editor/panels/StoryHotspotPanel.cpp
    src/editor/panels/StoryLayoutPanel.cpp
    src/editor/panels/StoryLayoutOverlay.cpp
    src/editor/scripts/ScriptAuthoringRegistry.cpp
    src/editor/scripts/ScriptAuthoringOperations.cpp
    src/editor/documents/EditorDocumentSession.cpp
    src/editor/documents/DocumentBatchTransaction.cpp
    src/editor/documents/DiagnosticOperations.cpp
    src/editor/preview/AssetThumbnailService.cpp
    src/editor/preview/DeveloperServices.cpp
    src/editor/ai/ProposalController.cpp
    src/editor/ai/ProposalOperations.cpp
    src/editor/ai/adapters/ProposalAdapters.cpp
    src/editor/panels/UiCatalogPanel.cpp
    src/editor/panels/SettingsPanel.cpp
    src/editor/panels/OutlinerPanel.cpp
    src/editor/panels/InspectorPanel.cpp
    src/editor/panels/ViewportPanel.cpp
    src/editor/panels/AssetBrowserPanel.cpp
    src/editor/panels/CapturePanel.cpp
    src/editor/panels/AnimationPanel.cpp
    src/editor/panels/GameplayDebugPanel.cpp
    src/editor/panels/BuildPanel.cpp
    src/editor/panels/ConsolePanel.cpp
    src/editor/SelectionService.cpp
    src/editor/properties/PropertyWidgets.cpp
    src/editor/console/ConsoleLogModel.cpp
    src/editor/commands/EditRegistry.cpp
    src/editor/commands/EditService.cpp
    src/editor/commands/EditTransaction.cpp
    src/editor/properties/PropertyEditorRegistry.cpp
    src/editor/properties/ReferencePickerService.cpp
    src/editor/commands/EditorOperations.cpp
    src/editor/commands/SceneEditOperations.cpp
    src/editor/commands/ContentEditOperations.cpp
    src/editor/viewport/SelectionBounds.cpp
    src/editor/viewport/EditorCameraService.cpp
    src/editor/viewport/GizmoController.cpp
    src/editor/documents/DocumentActionGuard.cpp
    src/editor/documents/EditorFeedback.cpp
    src/editor/documents/EditorTaskService.cpp
    src/editor/input/EditorInputRouter.cpp
    src/editor/input/ExternalFileDrop.cpp
    src/editor/EditorCameraController.cpp
    src/editor/EditorContext.cpp
    src/editor/EditorProjectEditing.cpp
    src/editor/EditorHierarchyEditing.cpp
    src/editor/content/ContentOperationService.cpp
    src/editor/content/PrefabAuthoringService.cpp
    src/editor/content/PrefabAuthoringOperations.cpp
    src/editor/panels/PrefabAuthoringPanel.cpp
    src/editor/material/MaterialEditingService.cpp
    src/editor/preview/ThumbnailProviderRegistry.cpp
    src/editor/panels/TextureAssetPanel.cpp
    src/editor/panels/AssetTransferPanel.cpp
    src/editor/panels/MaterialAssetPanel.cpp
    src/editor/panels/PhysicsAuthoringPanel.cpp
    src/editor/panels/DocumentTabs.cpp
    src/editor/panels/ScriptAuthoringPanel.cpp
    src/editor/panels/ProblemsPanel.cpp
    src/editor/panels/ContentAssistancePanel.cpp
    src/editor/viewport/ViewportOverlayRegistry.cpp
    src/editor/viewport/ViewportOverlays.cpp
    src/editor/viewport/PhysicsOverlays.cpp
    src/editor/content/AssetCatalog.cpp
    src/editor/content/ContentDirectoryModel.cpp
    src/editor/content/AssetEditorRegistry.cpp
    src/editor/content/AssetExportService.cpp
    src/editor/content/NodePresetRegistry.cpp
    src/editor/content/SceneNaming.cpp
    src/editor/content/ExternalDropImport.cpp
    src/editor/ui/ObjectCreationMenu.cpp
    src/editor/content/BuiltinGeometryService.cpp
    src/editor/AssetImportJob.cpp
    src/editor/EditorSession.cpp
    src/editor/study/NprStudy.cpp
    src/editor/study/NprStudyPanel.cpp
    src/editor/GameBuildJob.cpp
    src/editor/EditorAutomation.cpp
    src/editor/EditorWorkspace.cpp
    src/editor/EditorWorkspaceUI.cpp
    src/editor/EditorTheme.cpp
    src/editor/shell/EditorChrome.cpp
    src/editor/EditorToolbar.cpp
    src/editor/ImGuiEditorLayer.cpp
)
target_sources(AzureEditor PRIVATE src/assets/geometry/SurfaceCoverage.cpp)
target_link_libraries(AzureEditor PUBLIC AzureUi AzureRuntime AzurePlatform AzureProjectRuntime AzureAI
    PRIVATE AzureNativeProcess manifold::manifold pugixml::pugixml)
if(TARGET imgui::imgui)
    target_sources(AzureEditor PRIVATE third_party/ImGuizmo/ImGuizmo.cpp src/editor/viewport/ViewportGizmo.cpp)
    set_source_files_properties(third_party/ImGuizmo/ImGuizmo.cpp PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/wd4245>")
    target_include_directories(AzureEditor PRIVATE third_party/ImGuizmo)
    target_include_directories(AzureEditor PRIVATE third_party/ImViewGuizmo)
    target_link_libraries(AzureEditor PUBLIC imgui::imgui)
    target_compile_definitions(AzureEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
endif()

target_sources(AzureEditor PRIVATE
    src/editor/projects/ProjectOpenService.cpp
    src/editor/projects/ProjectTemplateCatalog.cpp
    src/editor/panels/ProjectBrowserPanel.cpp
    src/editor/panels/EnvironmentPanel.cpp
    src/editor/projects/ProjectCreateJob.cpp
    src/editor/projects/ProjectCenterController.cpp
    src/editor/projects/ProjectCenterView.cpp)

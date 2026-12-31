include(cmake/AzurePluginCatalog.cmake)

# Application policy. Hosts choose compiled providers, projects select which
# editor factories to instantiate and which runtime systems to run.
set(AZURE_EDITOR_PLUGINS "AzureNarrativeEditor;AzureUiEditor;AzureUnityImportEditor;AzureAnimatorGraphEditor;AzureAudioMixerEditor;AzureVfxEditor;AzureMaterialGraphEditor;AzureNprStudyEditor" CACHE STRING "Editor plugin targets, in registration order")
set(AZURE_RUNTIME_PLUGINS "AzureNarrativeRuntime" CACHE STRING "Runtime plugin targets for both applications")

include(src/narrative/NarrativeTargets.cmake)
include(src/plugins/narrative/document/DocumentTargets.cmake)
include(src/plugins/narrative/stages/StageTargets.cmake)
include(src/plugins/narrative/runtime/RuntimeTargets.cmake)
include(src/plugins/narrative/NarrativeTargets.cmake)
include(src/plugins/ui_editor/UiEditorTargets.cmake)
include(src/plugins/unity_import/UnityImportTargets.cmake)
include(src/plugins/animator_graph/AnimatorGraphTargets.cmake)
include(src/plugins/audio_mixer/AudioMixerTargets.cmake)
include(src/plugins/vfx_editor/VfxEditorTargets.cmake)
include(src/plugins/material_graph/MaterialGraphTargets.cmake)

add_library(AzureNprStudyEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/npr_study/NprStudy.cpp
    src/plugins/npr_study/NprStudyPanel.cpp)
target_link_libraries(AzureNprStudyEditor PUBLIC AzureEditor)
target_compile_definitions(AzureNprStudyEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureNprStudyEditor Editor
    plugins/npr_study/NprStudy.hpp azurerender::registerNprStudy)

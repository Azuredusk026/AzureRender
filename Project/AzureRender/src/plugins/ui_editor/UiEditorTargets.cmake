add_library(AzureUiEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/ui_editor/UiEditorPlugin.cpp
    src/plugins/ui_editor/UiDocument.cpp
    src/plugins/ui_editor/UiAssets.cpp
    src/plugins/ui_editor/UiEdits.cpp
    src/plugins/ui_editor/UiFiles.cpp
    src/plugins/ui_editor/UiDocumentModel.cpp
    src/plugins/ui_editor/Markup.cpp
    src/plugins/ui_editor/StyleSheet.cpp
    src/plugins/ui_editor/panels/Panel.cpp
    src/plugins/ui_editor/panels/Builder.cpp
    src/plugins/ui_editor/panels/Hierarchy.cpp
    src/plugins/ui_editor/panels/Inspector.cpp
    src/plugins/ui_editor/panels/Styles.cpp
    src/plugins/ui_editor/panels/MockPanel.cpp
    src/plugins/ui_editor/layout/Viewport.cpp
    src/plugins/ui_editor/layout/Layout.cpp
    src/plugins/ui_editor/layout/Canvas.cpp
    src/plugins/ui_editor/preview/GeometryRecorder.cpp
    src/plugins/ui_editor/preview/MockBindings.cpp
    src/plugins/ui_editor/preview/NativePreview.cpp
    src/plugins/ui_editor/preview/PreviewPainter.cpp
)
target_link_libraries(AzureUiEditor PUBLIC AzureEditor PRIVATE RmlUi::RmlUi)
target_compile_definitions(AzureUiEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureUiEditor Editor
    plugins/ui_editor/UiEditorPlugin.hpp azurerender::ui_editor::registerPlugin)

if(BUILD_TESTING)
    include(tests/ui_editor/UiEditorTests.cmake)
endif()

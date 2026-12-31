add_library(AzureVfxEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/vfx_editor/VfxEditorPlugin.cpp
    src/plugins/vfx_editor/ParticlePool.cpp
    src/plugins/vfx_editor/PoolGeometry.cpp
    src/plugins/vfx_editor/EmitterEdits.cpp
    src/plugins/vfx_editor/EmitterPreview.cpp
    src/plugins/vfx_editor/EmitterOverlay.cpp
    src/plugins/vfx_editor/VfxPanel.cpp
    src/plugins/vfx_editor/LifetimeCurve.cpp)
target_link_libraries(AzureVfxEditor PUBLIC AzureEditor)
target_compile_definitions(AzureVfxEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureVfxEditor Editor
    plugins/vfx_editor/VfxEditorPlugin.hpp azurerender::vfx_editor::registerPlugin)
if(BUILD_TESTING)
    include(tests/vfx_editor/VfxEditorTests.cmake)
endif()

add_library(AzureMaterialGraphEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/material_graph/MaterialGraphPlugin.cpp
    src/plugins/material_graph/Graph.cpp
    src/plugins/material_graph/NodeTypes.cpp
    src/plugins/material_graph/GraphCompiler.cpp
    src/plugins/material_graph/GraphBake.cpp
    src/plugins/material_graph/GraphShader.cpp
    src/plugins/material_graph/ShaderWorkspace.cpp
    src/plugins/material_graph/GraphFiles.cpp
    src/plugins/material_graph/GraphPublish.cpp
    src/plugins/material_graph/GraphDocument.cpp
    src/plugins/material_graph/GraphPanel.cpp
    src/plugins/material_graph/GraphToolbar.cpp
    src/plugins/material_graph/NodesCanvas.cpp
    src/plugins/material_graph/PreviewTextures.cpp
    src/plugins/material_graph/CameraStack.cpp
    src/plugins/material_graph/CameraPreview.cpp
    src/plugins/material_graph/VolumeBounds.cpp
    src/plugins/material_graph/VolumeOverlay.cpp)
target_link_libraries(AzureMaterialGraphEditor PUBLIC AzureEditor PRIVATE AzureAssetFormats)
target_include_directories(AzureMaterialGraphEditor PRIVATE "${STB_INCLUDE_DIR}")
target_compile_definitions(AzureMaterialGraphEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureMaterialGraphEditor Editor
    plugins/material_graph/MaterialGraphPlugin.hpp azurerender::material_graph::registerPlugin)
if(BUILD_TESTING)
    include(tests/material_graph/MaterialGraphTests.cmake)
endif()

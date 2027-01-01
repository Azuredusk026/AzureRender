add_library(AzureAnimatorGraphEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/animator_graph/AnimatorGraphPlugin.cpp
    src/plugins/animator_graph/GraphDocument.cpp
    src/plugins/animator_graph/GraphEdits.cpp
    src/plugins/animator_graph/GraphPreview.cpp
    src/plugins/animator_graph/GraphCanvas.cpp
    src/plugins/animator_graph/AnimatorGraphPanel.cpp
    src/plugins/animator_graph/GraphToolbar.cpp
    src/plugins/animator_graph/GraphProperties.cpp
    src/plugins/animator_graph/GraphTransitions.cpp)
target_link_libraries(AzureAnimatorGraphEditor PUBLIC AzureEditor)
target_compile_definitions(AzureAnimatorGraphEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
azure_plugin_entry(AzureAnimatorGraphEditor Editor
    plugins/animator_graph/AnimatorGraphPlugin.hpp azurerender::animator_graph::registerPlugin)
if(BUILD_TESTING)
    include(tests/animator_graph/AnimatorGraphTests.cmake)
endif()

add_library(AzureUnityImportEditor STATIC EXCLUDE_FROM_ALL
    src/plugins/unity_import/UnityImportJob.cpp
    src/plugins/unity_import/UnityImportPlugin.cpp
    src/plugins/unity_import/UnityImportPanel.cpp)
target_link_libraries(AzureUnityImportEditor PUBLIC AzureEditor PRIVATE AzureNativeProcess)
file(TO_CMAKE_PATH "${Python3_EXECUTABLE}" _unity_python)
target_compile_definitions(AzureUnityImportEditor PRIVATE AZURERENDER_HAS_IMGUI=1
    AZURE_UNITY_PYTHON="${_unity_python}"
    AZURE_UNITY_COMPILER="${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/unity")
azure_plugin_entry(AzureUnityImportEditor Editor
    plugins/unity_import/UnityImportPlugin.hpp azurerender::unity_import::registerPlugin)
if("AzureUnityImportEditor" IN_LIST AZURE_EDITOR_PLUGINS)
    install(DIRECTORY tools/importers/unity/
        DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools/importers/unity"
        COMPONENT UnityImportTools FILES_MATCHING PATTERN "*.py" PATTERN "__pycache__" EXCLUDE)
endif()
if(BUILD_TESTING AND WIN32)
    include(tests/importers/unity/WizardTests.cmake)
endif()

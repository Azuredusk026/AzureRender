add_executable(AzureUnityImportTests EXCLUDE_FROM_ALL tests/importers/unity/UnityImportTests.cpp)
target_link_libraries(AzureUnityImportTests PRIVATE AzureUnityImportEditor)
add_test(NAME AzureEditor.UnityImport COMMAND AzureUnityImportTests)
add_test(NAME AzureEditor.UnityWizard COMMAND "${Python3_EXECUTABLE}" -B -X utf8
    tests/importers/unity/test_unity_wizard.py)
add_test(NAME AzureEditor.UnityRuntime COMMAND "${Python3_EXECUTABLE}" -B -X utf8
    tests/importers/unity/check_runtime.py "$<TARGET_FILE_DIR:AzureRender>/lua.dll")
set_tests_properties(AzureEditor.UnityImport AzureEditor.UnityWizard AzureEditor.UnityRuntime PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(AzureUiEditorTests EXCLUDE_FROM_ALL
    tests/ui_editor/UiEditorTests.cpp
    tests/ui_editor/LayoutTests.cpp)
target_link_libraries(AzureUiEditorTests PRIVATE AzureUiEditor)
add_test(NAME AzureEditor.UiEditor COMMAND AzureUiEditorTests)
set_tests_properties(AzureEditor.UiEditor PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

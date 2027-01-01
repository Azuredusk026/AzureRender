add_executable(AzureNarrativeCommandTests tests/narrative/NarrativeCommandTests.cpp)
target_link_libraries(AzureNarrativeCommandTests PRIVATE AzureNarrative)
add_test(NAME AzureNarrative.Commands COMMAND AzureNarrativeCommandTests)

add_executable(AzureNarrativeAuthoringTests tests/narrative/NarrativeAuthoringTests.cpp)
target_link_libraries(AzureNarrativeAuthoringTests PRIVATE AzureNarrativeEditor)
add_test(NAME AzureNarrative.Authoring COMMAND AzureNarrativeAuthoringTests
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/narrative")

add_executable(AzureStoryDirectorTests tests/narrative/StoryDirectorTests.cpp)
target_link_libraries(AzureStoryDirectorTests PRIVATE AzureNarrativeEditor)
add_test(NAME AzureNarrative.StoryDirector COMMAND AzureStoryDirectorTests
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/empty-3d")
if(WIN32 AND "AzureNarrativeEditor" IN_LIST AZURE_EDITOR_PLUGINS)
    add_test(NAME AzureEditor.StoryDirectorGpu COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_story_director.py" --executable "$<TARGET_FILE:AzureRender>")
    set_tests_properties(AzureEditor.StoryDirectorGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
    add_test(NAME AzureEditor.StoryLayoutGpu COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_story_layout.py" --editor "$<TARGET_FILE:AzureRender>"
        --source "${CMAKE_CURRENT_SOURCE_DIR}/examples/visual-novel")
    set_tests_properties(AzureEditor.StoryLayoutGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)

    # Use the Workbench layout for the fixed-frame workbench.sequence replay.
    # Keep the changing GPU timing overlay outside its pixel comparisons.
    # StoryLayoutGpu exercises the normal startup layout and the live stage.
    if(TEST AzureEditor.VisualNovelGpu)
        set_property(TEST AzureEditor.VisualNovelGpu APPEND PROPERTY ENVIRONMENT
            "AZURERENDER_EDITOR_WORKSPACE=workbench"
            "AZURERENDER_EDITOR_UI_ACTIONS=${CMAKE_CURRENT_SOURCE_DIR}/tests/narrative/visual_novel_workbench.json")
    endif()
endif()

add_executable(AzureNarrativeDocumentTests tests/narrative/NarrativeDocumentTests.cpp)
target_link_libraries(AzureNarrativeDocumentTests PRIVATE AzureNarrativeDocuments)
add_test(NAME AzureNarrative.Documents COMMAND AzureNarrativeDocumentTests)

add_executable(AzureNarrativeCoreTests tests/narrative/NarrativeCoreTests.cpp)
target_link_libraries(AzureNarrativeCoreTests PRIVATE AzureNarrative)
add_test(NAME AzureNarrative.Core COMMAND AzureNarrativeCoreTests)

add_executable(AzureNarrativeStageTests tests/narrative/NarrativeStageTests.cpp)
target_link_libraries(AzureNarrativeStageTests PRIVATE AzureNarrativeStages)
add_test(NAME AzureNarrative.Stages COMMAND AzureNarrativeStageTests
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/narrative/project.azureproject")

add_executable(AzureLayeredProgramTests tests/narrative/LayeredProgramTests.cpp)
target_link_libraries(AzureLayeredProgramTests PRIVATE AzureNarrativeStages)
add_test(NAME AzureNarrative.LayeredProgram COMMAND AzureLayeredProgramTests
    "${CMAKE_CURRENT_SOURCE_DIR}/examples/narrative/assets")

add_executable(AzureSceneServiceTests tests/narrative/SceneServiceTests.cpp)
target_link_libraries(AzureSceneServiceTests PRIVATE AzureScriptingHost)
add_test(NAME AzureEngine.SceneServices COMMAND AzureSceneServiceTests)

add_executable(AzureNarrativeRuntimeTests tests/narrative/NarrativeRuntimeTests.cpp)
target_link_libraries(AzureNarrativeRuntimeTests PRIVATE AzureNarrativeRuntime)
add_test(NAME AzureNarrative.Runtime COMMAND AzureNarrativeRuntimeTests)

add_executable(AzureGameplayBridgeTests tests/narrative/GameplayBridgeTests.cpp)
target_link_libraries(AzureGameplayBridgeTests PRIVATE AzureNarrative)
add_test(NAME AzureNarrative.Gameplay COMMAND AzureGameplayBridgeTests)

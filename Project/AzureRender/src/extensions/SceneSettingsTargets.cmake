add_library(AzureSceneSettings OBJECT
    "${CMAKE_CURRENT_LIST_DIR}/SceneSettings.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/BuiltinSceneSettings.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../scenes/BlackholeSettings.cpp")
target_link_libraries(AzureSceneSettings PRIVATE AzureBuildOptions)
target_sources(AzureRenderCore PRIVATE $<TARGET_OBJECTS:AzureSceneSettings>)

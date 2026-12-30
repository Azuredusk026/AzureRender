target_sources(AzureRenderFeatures PRIVATE
    ContactSpray.cpp
    FootPressure.cpp
    HeightGrid.cpp
    SprayDraw.cpp
    SlideContacts.cpp
    SurfaceEvolution.cpp
    SurfaceMesh.cpp
    SurfaceField.cpp
    SurfaceDraw.cpp
    GranularSurfaceFeature.cpp)

if(BUILD_TESTING)
    set(test_root "${CMAKE_CURRENT_LIST_DIR}/../../../../tests")
    add_executable(AzureSurfaceMeshTests "${test_root}/granular/SurfaceMeshTests.cpp")
    target_link_libraries(AzureSurfaceMeshTests PRIVATE AzureRenderCore)
    add_test(NAME AzureRender.SurfaceMesh COMMAND AzureSurfaceMeshTests)
    add_executable(AzureSurfaceFieldTests "${test_root}/granular/SurfaceFieldTests.cpp")
    target_include_directories(AzureSurfaceFieldTests PRIVATE "${test_root}")
    target_link_libraries(AzureSurfaceFieldTests PRIVATE AzureRenderCore)
    add_dependencies(AzureSurfaceFieldTests AzureRenderShaders)
    add_test(NAME AzureRender.SurfaceFieldGpu COMMAND AzureSurfaceFieldTests "${SHADER_BINARY_DIR}")
    set_tests_properties(AzureRender.SurfaceFieldGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 90)
endif()

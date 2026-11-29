add_subdirectory(src/render/features/atmosphere)
add_subdirectory(src/render/features/ocean)
add_subdirectory(src/render/features/volumetric_clouds)

add_library(AzureRenderFeatures OBJECT
    "${CMAKE_CURRENT_LIST_DIR}/RenderPipeline.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../render/features/atmosphere/AtmosphereFeature.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../render/features/volumetric_clouds/VolumetricCloudsFeature.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../render/features/ocean/FftOceanFeature.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../scenes/SampleRenderFeatures.cpp")

target_include_directories(AzureRenderFeatures PRIVATE "${CMAKE_CURRENT_LIST_DIR}/..")
target_link_libraries(AzureRenderFeatures PRIVATE AzureFoundation Vulkan::Vulkan nlohmann_json::nlohmann_json)
target_sources(AzureRenderCore PRIVATE $<TARGET_OBJECTS:AzureRenderFeatures>)

if(BUILD_TESTING)
    add_executable(AzureEnvironmentComponentTests tests/EnvironmentComponentTests.cpp)
    target_include_directories(AzureEnvironmentComponentTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/..")
    add_test(NAME AzureEngine.EnvironmentComponents COMMAND AzureEnvironmentComponentTests)
    add_subdirectory(tests/arch_reflection_history)
    add_executable(AzureCloudTransportGpuTests "${CMAKE_CURRENT_LIST_DIR}/../render/features/volumetric_clouds/tests/CloudTransportGpuTests.cpp")
    target_include_directories(AzureCloudTransportGpuTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../tests")
    target_link_libraries(AzureCloudTransportGpuTests PRIVATE AzureRenderCore AzureVolumetricClouds)
    add_dependencies(AzureCloudTransportGpuTests AzureRenderShaders)
    add_test(NAME AzureRender.CloudTransportGpu COMMAND AzureCloudTransportGpuTests "${SHADER_BINARY_DIR}")
    set_tests_properties(AzureRender.CloudTransportGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
    add_executable(AzureFftOceanGpuTests "${CMAKE_CURRENT_LIST_DIR}/../render/features/ocean/tests/OceanGpuTests.cpp")
    target_include_directories(AzureFftOceanGpuTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../tests")
    target_link_libraries(AzureFftOceanGpuTests PRIVATE AzureRenderCore AzureOceanSpectrum)
    add_dependencies(AzureFftOceanGpuTests AzureRenderShaders)
    add_test(NAME AzureRender.FftOceanGpu COMMAND AzureFftOceanGpuTests "${SHADER_BINARY_DIR}")
    set_tests_properties(AzureRender.FftOceanGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
    add_executable(AzureAtmosphereGpuTests "${CMAKE_CURRENT_LIST_DIR}/../render/features/atmosphere/tests/AtmosphereGpuTests.cpp")
    target_include_directories(AzureAtmosphereGpuTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../tests")
    target_link_libraries(AzureAtmosphereGpuTests PRIVATE AzureRenderCore AzureAtmosphere)
    add_dependencies(AzureAtmosphereGpuTests AzureRenderShaders)
    add_test(NAME AzureRender.AtmosphereGpu COMMAND AzureAtmosphereGpuTests "${SHADER_BINARY_DIR}")
    set_tests_properties(AzureRender.AtmosphereGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
    add_executable(AzureRenderPipelineTests
        "${CMAKE_CURRENT_LIST_DIR}/../../tests/RenderPipelineTests.cpp")
    target_link_libraries(AzureRenderPipelineTests PRIVATE AzureRuntime)
    add_dependencies(AzureRenderPipelineTests AzureRenderShaders)
    add_test(NAME AzureRender.Pipeline COMMAND AzureRenderPipelineTests "${SHADER_BINARY_DIR}")
endif()

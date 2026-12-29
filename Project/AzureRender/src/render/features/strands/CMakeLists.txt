target_sources(AzureRenderFeatures PRIVATE StrandGroom.cpp)

if(BUILD_TESTING)
    set(engine_root "${CMAKE_CURRENT_LIST_DIR}/../../../..")
    add_executable(AzureStrandGroomTests "${engine_root}/tests/strands/StrandGroomTests.cpp")
    target_link_libraries(AzureStrandGroomTests PRIVATE AzureRuntime AzureRenderCore)
    add_test(NAME AzureRender.StrandGroom COMMAND AzureStrandGroomTests)
    set(model_dir "${engine_root}/projects/ember-grove/assets")
    add_test(NAME AzureRender.StrandAssets COMMAND AzureStrandGroomTests
             "${model_dir}/mask.glb" "${model_dir}/body.glb" "${model_dir}/tail.glb")
endif()

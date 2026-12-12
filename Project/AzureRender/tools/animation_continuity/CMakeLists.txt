add_executable(AzureContinuityReplay Replay.cpp)
target_link_libraries(AzureContinuityReplay PRIVATE AzureRuntime)
set_target_properties(AzureContinuityReplay PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
add_test(NAME AzureEngine.AnimationContinuity
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/audit.py"
        --replay $<TARGET_FILE:AzureContinuityReplay>)
add_test(NAME AzureTools.AnimationContinuity
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_audit.py")
add_test(NAME AzureEngine.CourierContinuity
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/courier.py"
        --replay $<TARGET_FILE:AzureContinuityReplay>)

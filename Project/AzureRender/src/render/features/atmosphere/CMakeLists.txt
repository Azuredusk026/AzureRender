cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(AzureAtmosphere LANGUAGES CXX)
    include(CTest)
endif()

add_library(AzureAtmosphere STATIC Transmittance.cpp)
target_compile_features(AzureAtmosphere PUBLIC cxx_std_17)
target_include_directories(AzureAtmosphere PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if(BUILD_TESTING)
    add_executable(AzureAtmosphereTransmittanceTests tests/TransmittanceTests.cpp)
    target_link_libraries(AzureAtmosphereTransmittanceTests PRIVATE AzureAtmosphere)
    add_test(NAME AzureRender.AtmosphereTransmittance COMMAND AzureAtmosphereTransmittanceTests)
endif()

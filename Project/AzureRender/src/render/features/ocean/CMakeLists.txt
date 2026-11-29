add_library(AzureOceanSpectrum STATIC OceanSpectrum.cpp)
target_include_directories(AzureOceanSpectrum PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
target_compile_features(AzureOceanSpectrum PUBLIC cxx_std_20)

if(BUILD_TESTING)
    add_executable(AzureOceanSpectrumTests ../../../../tests/ocean/OceanSpectrumTests.cpp)
    target_link_libraries(AzureOceanSpectrumTests PRIVATE AzureOceanSpectrum)
    add_test(NAME AzureEngine.OceanSpectrum COMMAND AzureOceanSpectrumTests)
endif()

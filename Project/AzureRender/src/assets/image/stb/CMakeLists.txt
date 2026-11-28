add_library(AzureStbImageWriter OBJECT StbImageWriter.cpp)
target_include_directories(AzureStbImageWriter PRIVATE "${STB_INCLUDE_DIR}")

# The third-party PNG encoder runs for every captured frame in Debug replays.
if(MSVC)
    string(REGEX REPLACE "(^| )[-/]RTC[1su]+( |$)" " " CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    set_property(TARGET AzureStbImageWriter PROPERTY MSVC_RUNTIME_CHECKS "")
    target_compile_options(AzureStbImageWriter PRIVATE "$<$<CONFIG:Debug>:/O2>")
endif()

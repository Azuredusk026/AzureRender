# The graph compiler only consumes value types and abstract recording interfaces.
add_library(AzureRhiContracts INTERFACE)
target_compile_features(AzureRhiContracts INTERFACE cxx_std_17)
target_include_directories(AzureRhiContracts INTERFACE "${CMAKE_CURRENT_LIST_DIR}/..")
target_include_directories(AzureRhiContracts SYSTEM INTERFACE "${Vulkan_INCLUDE_DIRS}")

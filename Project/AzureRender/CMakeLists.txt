cmake_minimum_required(VERSION 3.20)

list(PREPEND VCPKG_OVERLAY_PORTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/vcpkg-overlays")
list(REMOVE_DUPLICATES VCPKG_OVERLAY_PORTS)

project(
    AzureRender
    VERSION 0.1.0
    DESCRIPTION "Portfolio-first Vulkan stylized renderer"
    LANGUAGES C CXX
)

include(CTest)
include(cmake/AzureDependencies.cmake)

include(cmake/AzureContracts.cmake)
include(cmake/AzureEngine.cmake)

# Select the project policy at the application boundary.
add_subdirectory(examples/exploration)
set(AZURE_PROJECT_MODULE AzureExploration)
include(src/app/cmake/ApplicationTargets.cmake)

if(BUILD_TESTING)
    include(tests/cmake/Workspace.cmake)
endif()
include(cmake/AzureInstallation.cmake)
azure_apply_windows_manifest()

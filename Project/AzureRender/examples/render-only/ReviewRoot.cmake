# The review archive places this entry point at its root as CMakeLists.txt.
cmake_minimum_required(VERSION 3.20)
list(PREPEND VCPKG_OVERLAY_PORTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/vcpkg-overlays")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json" manifest)
string(JSON version GET "${manifest}" version-string)
project(AzureRender VERSION ${version} LANGUAGES C CXX)

option(BUILD_TESTING "Build the self-contained rendering checks" ON)
set(review_checks "${BUILD_TESTING}")
# The workspace integration suites require project fixtures outside the archive.
set(BUILD_TESTING OFF)
set(AZURE_OMIT_BLACKHOLE_EXAMPLE ON)
include(cmake/AzureDependencies.cmake)
include(cmake/AzureEngine.cmake)
add_subdirectory(examples/render-only)
set(AZURE_PROJECT_MODULE AzureRenderOnly)
include(src/app/cmake/ApplicationTargets.cmake)

set(BUILD_TESTING "${review_checks}")
if(BUILD_TESTING)
    enable_testing()
    include(tests/cmake/RenderEssentials.cmake)
endif()
azure_apply_windows_manifest()

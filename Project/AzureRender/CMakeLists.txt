cmake_minimum_required(VERSION 3.20)

list(PREPEND VCPKG_OVERLAY_PORTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/vcpkg-overlays")
list(REMOVE_DUPLICATES VCPKG_OVERLAY_PORTS)

project(
    AzureRender
    VERSION 0.1.0
    DESCRIPTION "Portfolio-first Vulkan stylized renderer"
    LANGUAGES C CXX
)

if(MSVC)
    foreach(_azure_linker_var CMAKE_EXE_LINKER_FLAGS_DEBUG CMAKE_SHARED_LINKER_FLAGS_DEBUG CMAKE_MODULE_LINKER_FLAGS_DEBUG)
        string(REGEX REPLACE "(^| )/[Ii][Nn][Cc][Rr][Ee][Mm][Ee][Nn][Tt][Aa][Ll](:[Yy][Ee][Ss])?( |$)" " " ${_azure_linker_var} "${${_azure_linker_var}}")
        string(STRIP "${${_azure_linker_var}}" ${_azure_linker_var})
        if(NOT "${${_azure_linker_var}}" MATCHES "/[Ii][Nn][Cc][Rr][Ee][Mm][Ee][Nn][Tt][Aa][Ll]:[Nn][Oo]")
            set(${_azure_linker_var} "${${_azure_linker_var}} /INCREMENTAL:NO")
        endif()
    endforeach()
endif()

include(CTest)
include(cmake/AzureDependencies.cmake)

include(cmake/AzureContracts.cmake)
include(cmake/AzureEngine.cmake)
include(src/gameplay/contracts/GameplayContracts.cmake)

# Select the project policy at the application boundary.
add_subdirectory(examples/exploration)
set(AZURE_PROJECT_MODULE AzureExploration)
include(src/app/cmake/ApplicationTargets.cmake)

if(BUILD_TESTING)
    include(tests/cmake/Workspace.cmake)
    add_executable(AzureNodeGraphWidgetTests src/ui/tests/NodeGraphWidgetTests.cpp)
    target_link_libraries(AzureNodeGraphWidgetTests PRIVATE AzureUi)
    add_test(NAME AzureUi.NodeGraphWidgets COMMAND AzureNodeGraphWidgetTests)
endif()
include(cmake/AzureInstallation.cmake)
azure_apply_windows_manifest()

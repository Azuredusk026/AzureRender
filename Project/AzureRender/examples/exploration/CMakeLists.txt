# Old version-one projects can omit runtime. Embed the profile so they still
# load when a distributed Player has no access to the sample's asset tree.
get_filename_component(project_file
    "${CMAKE_CURRENT_LIST_DIR}/../../assets_public/exploration/project.azureproject" ABSOLUTE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${project_file}")
file(READ "${project_file}" project_document)
string(JSON runtime_profile GET "${project_document}" runtime)
configure_file(ExplorationDefaults.hpp.in ExplorationDefaults.hpp @ONLY)

set(exploration_bindings "${CMAKE_CURRENT_BINARY_DIR}/ExplorationBindings.hpp")
add_custom_command(OUTPUT "${exploration_bindings}"
    COMMAND AzureMetaGen "${exploration_bindings}" ExplorationComponents.hpp
            --installer installExplorationComponents
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS AzureMetaGen ExplorationComponents.hpp
    VERBATIM)
add_library(AzureExploration STATIC ExplorationModule.cpp "${exploration_bindings}")
target_link_libraries(AzureExploration PRIVATE AzureGameplay)
target_include_directories(AzureExploration PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

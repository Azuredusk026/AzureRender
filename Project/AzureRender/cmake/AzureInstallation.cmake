install(TARGETS AzureRender AzurePlayer AzureMetaGen AzureGeometryCompiler AzureAssetExchange AzureMaterialValidator RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contracts/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/contracts")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/write_engine_contracts.py"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/engine-delivery.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/p3-implementation.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
if(MSVC)
    if(MSVC_VERSION GREATER_EQUAL 1930)
        # CMake 3.20's runtime module recognizes VC142; VS2022 ships VC143.
        set(AZURE_MSVC_REDIST_ROOT "$ENV{VCToolsRedistDir}" CACHE PATH "MSVC redistributable root")
        get_filename_component(AZURE_MSVC_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
        get_filename_component(AZURE_MSVC_VC "${AZURE_MSVC_BIN}/../../../../../.." ABSOLUTE)
        file(GLOB AZURE_MSVC_CRT_CANDIDATES
            "${AZURE_MSVC_REDIST_ROOT}/x64/Microsoft.VC143.CRT/msvcp140.dll"
            "${AZURE_MSVC_VC}/Redist/MSVC/*/x64/Microsoft.VC143.CRT/msvcp140.dll")
        list(SORT AZURE_MSVC_CRT_CANDIDATES COMPARE NATURAL ORDER DESCENDING)
        if(NOT AZURE_MSVC_CRT_CANDIDATES)
            message(FATAL_ERROR "VC143 runtime missing; set AZURE_MSVC_REDIST_ROOT to its redistributable root")
        endif()
        list(GET AZURE_MSVC_CRT_CANDIDATES 0 AZURE_MSVC_CRT_FILE)
        get_filename_component(AZURE_MSVC_CRT_DIR "${AZURE_MSVC_CRT_FILE}" DIRECTORY)
        file(GLOB AZURE_MSVC_CRT_DLLS "${AZURE_MSVC_CRT_DIR}/*.dll")
        install(FILES ${AZURE_MSVC_CRT_DLLS} DESTINATION "${CMAKE_INSTALL_BINDIR}")
    else()
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION "${CMAKE_INSTALL_BINDIR}")
        include(InstallRequiredSystemLibraries)
    endif()
endif()
if(MINGW)
    if(NOT AZURERENDER_MINGW_RUNTIME_FILES)
        message(FATAL_ERROR "MinGW runtime DLLs were not found")
    endif()
    install(
        FILES ${AZURERENDER_MINGW_RUNTIME_FILES}
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
# Install the active catalog, even if a previous build left other binaries.
install(FILES ${AZURE_RUNTIME_SHADERS}
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/shaders"
    COMPONENT RuntimeShaders)
# Install the asset contents when a development worktree uses a directory junction.
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c
            "import pathlib, sys; sys.stdout.reconfigure(encoding='utf-8'); print(pathlib.Path(sys.argv[1]).resolve(strict=True).as_posix(), end='')"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets_public"
    OUTPUT_VARIABLE AZURE_INSTALL_PUBLIC_ASSETS
    ENCODING UTF-8
    COMMAND_ERROR_IS_FATAL ANY)
install(
    DIRECTORY "${AZURE_INSTALL_PUBLIC_ASSETS}/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/assets_public"
    PATTERN ".azure" EXCLUDE
    PATTERN "*.tmp" EXCLUDE)
# Authoring templates are installed outside the shared runtime asset mount.
function(azure_install_project_templates)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/examples")
    set(target "${CMAKE_INSTALL_DATADIR}/AzureRender/examples")
    set(registry "${source}/project-templates.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${registry}")
    file(READ "${registry}" document)
    string(JSON version GET "${document}" schemaVersion)
    string(JSON count LENGTH "${document}" templates)
    if(NOT version EQUAL 1 OR count GREATER 32)
        message(FATAL_ERROR "Unsupported project template catalog")
    endif()
    install(FILES "${registry}" DESTINATION "${target}")
    if(count EQUAL 0)
        return()
    endif()
    math(EXPR last "${count} - 1")
    set(ids scene game)
    foreach(index RANGE 0 ${last})
        string(JSON id GET "${document}" templates ${index} id)
        string(LENGTH "${id}" length)
        if(NOT id MATCHES "^[a-z0-9][a-z0-9-]*$" OR id MATCHES "-$" OR length GREATER 64 OR id IN_LIST ids)
            message(FATAL_ERROR "Invalid or duplicate project template id: ${id}")
        endif()
        list(APPEND ids "${id}")
        install(FILES "${source}/${id}/project.azureproject" DESTINATION "${target}/${id}")
        install(DIRECTORY "${source}/${id}/assets" DESTINATION "${target}/${id}"
            PATTERN ".azure" EXCLUDE PATTERN "*.tmp" EXCLUDE)
        install(FILES "${source}/${id}/config/engine-settings.json" DESTINATION "${target}/${id}/config" OPTIONAL)
        install(FILES "${source}/${id}/GAME-GUIDE.md" "${source}/${id}/QUALITY.json"
            DESTINATION "${target}/${id}" OPTIONAL)
    endforeach()
endfunction()
azure_install_project_templates()
set(AZURE_DOCUMENTATION_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/index.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/getting-started.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/architecture.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/character-rendering.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/blackhole-rendering.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/assets-and-editor.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/development-and-release.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/reference.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/documentation-standard.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/azure-engine-plan.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/render-core-implementation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/compute-passes.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/character-finish.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/environment-assets.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/editor-game-ui.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/prop-event-track.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/clustered-lighting.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/render-graph.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/rhi-synchronization.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/scene-data.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/parallel-submission.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/windows-acceptance.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/engine-foundation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/system-composition.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/edit-operations.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/observations-generation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/ui-settings.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/content-proposals.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/development-previews.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/procedural-content.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/shader-modules.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/resource-visibility.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/reference/developer-cli.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/g0-implementation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/g1-implementation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/g2-implementation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/g3-implementation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/g4-implementation.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/reflection.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/assets-levels.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/physics-input.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/scripts-gameplay.md")
install(FILES ${AZURE_DOCUMENTATION_FILES}
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender")
include(cmake/AzureDocumentationInstall.cmake)
foreach(AZURE_DOCUMENTATION_FILE IN LISTS AZURE_DOCUMENTATION_FILES)
    file(RELATIVE_PATH AZURE_DOCUMENTATION_RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${AZURE_DOCUMENTATION_FILE}")
    if(AZURE_DOCUMENTATION_RELATIVE MATCHES "^docs/")
        get_filename_component(AZURE_DOCUMENTATION_DIRECTORY "${AZURE_DOCUMENTATION_RELATIVE}" DIRECTORY)
        install(FILES "${AZURE_DOCUMENTATION_FILE}"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/${AZURE_DOCUMENTATION_DIRECTORY}")
    endif()
endforeach()
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/docs/tutorials/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/tutorials")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/docs/media/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/media" OPTIONAL)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/blackhole-performance.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-03-blackhole-optimization.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
include(cmake/AzureNotices.cmake)
azure_install_notices(AZURE_NOTICE_DIGESTS)
if(WIN32)
    install(FILES "$<TARGET_FILE:glfw>" DESTINATION "${CMAKE_INSTALL_BINDIR}")
    file(GLOB AZURE_RUNTIME_DLLS
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/*.dll")
    install(FILES ${AZURE_RUNTIME_DLLS}
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
elseif(UNIX)
    install(
        FILES "$<TARGET_FILE:glfw>"
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
        RENAME "libglfw.so.3")
endif()

set(CPACK_PACKAGE_NAME "AzureRender")
set(CPACK_PACKAGE_VENDOR "AzureRender Project")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}-rc1")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Vulkan stylized renderer and editor RC")
if(WIN32)
    if(CMAKE_GENERATOR_PLATFORM MATCHES "^[Aa][Rr][Mm]64$"
        OR CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^[Aa][Rr][Mm]64$")
        set(AZURERENDER_PACKAGE_ARCH "arm64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(AZURERENDER_PACKAGE_ARCH "x64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(AZURERENDER_PACKAGE_ARCH "x86")
    else()
        message(FATAL_ERROR
            "Cannot determine Windows package architecture from the configured target")
    endif()
else()
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" AZURERENDER_PACKAGE_ARCH)
    if(AZURERENDER_PACKAGE_ARCH STREQUAL "")
        message(FATAL_ERROR "CMAKE_SYSTEM_PROCESSOR is required for package naming")
    endif()
endif()
set(CPACK_PACKAGE_FILE_NAME
    "AzureRender-${CPACK_PACKAGE_VERSION}-${CMAKE_SYSTEM_NAME}-${AZURERENDER_PACKAGE_ARCH}")
set(AZURE_SCRIPT_BACKENDS "\"lua\"")
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    set(AZURE_SCRIPT_BACKENDS "\"lua\", \"coreclr\", \"nativeaot\"")
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/runtime-build-$<CONFIG>.json"
    CONTENT "{\n  \"schemaVersion\": 1,\n  \"engineVersion\": \"${PROJECT_VERSION}\",\n  \"configuration\": \"$<CONFIG>\",\n  \"architecture\": \"${AZURERENDER_PACKAGE_ARCH}\",\n  \"platform\": \"${CMAKE_SYSTEM_NAME}\",\n  \"scriptBackends\": [${AZURE_SCRIPT_BACKENDS}],\n  \"noticeDigests\": ${AZURE_NOTICE_DIGESTS}\n}\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/runtime-build-$<CONFIG>.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender" RENAME "runtime-build.json" COMPONENT AzureNotices)
if(BUILD_TESTING AND NOT IS_ABSOLUTE "${CMAKE_INSTALL_DATADIR}")
    set(azure_notice_ports)
    if(VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
        set(azure_notice_ports --ports "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share")
    endif()
    add_test(NAME AzureEngine.DistributionNotices
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_distribution_notices.py"
            --cmake "${CMAKE_COMMAND}" --build "${CMAKE_CURRENT_BINARY_DIR}"
            --config "$<CONFIG>" --data-dir "${CMAKE_INSTALL_DATADIR}" ${azure_notice_ports})
endif()
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/build_game.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/game_delivery.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/game_public_assets.py"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_bridge.py"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tools/ai/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools/ai"
    FILES_MATCHING PATTERN "*.py" PATTERN "__pycache__" EXCLUDE)
set(CPACK_GENERATOR "ZIP;TGZ")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)


install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/editor-game-ui.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/game-publishing.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/build-reproducibility.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/exploration-gameplay.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/playable-performance.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/scene-visibility.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/u0-implementation.md" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/p0-implementation.md" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/third-person-playable-plan.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-05-quality-round.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-05-repository-plan.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-05-playable-quality-plan.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-05-editor-ui-plan.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-06-engine-evolution.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-06-engine-foundation-steps.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-06-ai-native-editor-steps.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-06-engine-specialized-steps.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-07-editor-usability.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-08-editor-acceptance.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/editor-usability-manifest.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/assets/extended-formats.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/assets")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/scene-2d.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/content-expansion-manifest.json" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-12-content-expansion.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/script-services.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/tutorials/managed-scripts.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/tutorials")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/g11-implementation.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/schemas/script_bindings.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/schemas")
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    install(DIRECTORY "${AZURE_MANAGED_OUTPUT}/coreclr/" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/scripting/coreclr" FILES_MATCHING PATTERN "*.dll" PATTERN "*.json")
    install(FILES "${AZURE_MANAGED_OUTPUT}/nativeaot/Azure.Engine.Native.dll" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/scripting/nativeaot")
    install(FILES "${AZURE_MANAGED_OUTPUT}/manifest.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/scripting")
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/physics-authoring.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")


install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/content-workflows.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/tutorials/editor-interaction.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/tutorials")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-08-content-workflows.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-09-character-rendering-repair.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-09-character-presentation-refinement.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/project-workspace.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-09-editor-productization.md" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/hazel-fermion-manifest.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/property-editing.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/content-transactions.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime"
    FILES_MATCHING PATTERN "*.md")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-10-p5-closure-and-user-experience.md" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/authoring-usability-manifest.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-11-pipeline-inspection.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-11-asset-format-expansion.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/asset-format-manifest.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

install(FILES docs/runtime/image-format-import.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES docs/runtime/texture-containers.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES docs/runtime/audio-format-import.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES docs/runtime/asset-exchange.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")


if(WIN32)
    install(TARGETS AzureGameLauncher RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    file(TO_CMAKE_PATH "${Python3_EXECUTABLE}" AZURE_INSTALL_PYTHON_EXECUTABLE)
    install(CODE "execute_process(COMMAND \"${AZURE_INSTALL_PYTHON_EXECUTABLE}\" \"${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/install_python_runtime.py\" --destination \"\${CMAKE_INSTALL_PREFIX}/share/AzureRender/tools/python\" COMMAND_ERROR_IS_FATAL ANY)")
endif()

install(DIRECTORY assets_public/brand DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/assets_public")
if(WIN32)
    # The editor can open the selection popup without traversing the install tree.
    install(CODE "
        set(example_share \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/AzureRender\")
        execute_process(COMMAND \"${AZURE_INSTALL_PYTHON_EXECUTABLE}\" -B
            \"${CMAKE_CURRENT_SOURCE_DIR}/tools/cli/release/game_public_assets.py\" --catalog \"\${example_share}\"
            COMMAND_ERROR_IS_FATAL ANY)
        list(APPEND CMAKE_INSTALL_MANIFEST_FILES \"\${example_share}/tools/public-examples.json\")
    ")
endif()

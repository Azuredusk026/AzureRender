if(NOT TARGET "${AZURE_PROJECT_MODULE}")
    message(FATAL_ERROR "Select one project module before creating application targets")
endif()
add_library(AzureProjectRuntime STATIC src/app/ProjectRuntimeAssembly.cpp)
target_link_libraries(AzureProjectRuntime PRIVATE ${AZURE_PROJECT_MODULE})
target_link_libraries(AzureProjectRuntime PUBLIC AzureGameplay AzureLuaScripting)
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    target_link_libraries(AzureProjectRuntime PUBLIC AzureManagedScripting)
    target_compile_definitions(AzureProjectRuntime PRIVATE AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE=1)
else()
    target_compile_definitions(AzureProjectRuntime PRIVATE AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE=0)
endif()

include(src/editor/EditorTargets.cmake)
include(src/plugins/PluginTargets.cmake)

add_library(AzureRenderEngine OBJECT
    src/app/AzureRenderApp.cpp
    src/app/AzureRenderFrame.cpp
    src/app/AzureRenderGameplay.cpp
    src/app/AzureRenderSupport.cpp
    src/app/AzureRenderValidation.cpp
    src/app/AzureRenderSettings.cpp
    src/app/LocalMediaService.cpp
    src/app/AzureRenderDevice.cpp
    src/app/AzureRenderCapture.cpp
    src/app/AzureRenderDescriptors.cpp
    src/app/AzureRenderPipeline.cpp
    src/app/AzureRenderResources.cpp
)
target_link_libraries(AzureRenderEngine PUBLIC
    AzureSceneRenderers AzurePlatform AzureProjectRuntime AzureHostOptions AzureHostValidation AzureHostView)
target_include_directories(AzureRenderEngine PRIVATE "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")

add_library(AzureRenderHost STATIC src/app/EditorFrontend.cpp
    src/app/EditorFrontendTelemetry.cpp
    src/app/EditorFrontendRuntime.cpp src/app/EditorStudioLight.cpp
    src/app/EditorFrontendFrame.cpp src/app/EditorFrontendSession.cpp src/app/AzureRenderDevtools.cpp)
target_link_libraries(AzureRenderHost PUBLIC AzureEditor AzureDevtools AzureGeometryProcess)
if(TARGET imgui::imgui)
    target_compile_definitions(AzureRenderHost PRIVATE AZURERENDER_HAS_IMGUI=1)
endif()
add_library(AzurePlayerHost STATIC src/app/PlayerFrontend.cpp)
foreach(AZURE_HOST_TARGET AzureRenderHost AzurePlayerHost)
    target_link_libraries(${AZURE_HOST_TARGET} PUBLIC AzureRenderEngine)
    target_include_directories(${AZURE_HOST_TARGET} PRIVATE "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")
endforeach()
function(azure_editor_application host)
    add_executable(${host} ${ARGN} src/main.cpp)
    add_dependencies(${host} AzureRuntimeShaders AzureGeometryCompiler)
    target_link_libraries(${host} PRIVATE AzureRenderHost Vulkan::Vulkan glfw
        nlohmann_json::nlohmann_json GPUOpen::VulkanMemoryAllocator OpenEXR::OpenEXR)
    target_include_directories(${host} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")
    target_compile_definitions(${host} PRIVATE AZURERENDER_DEVELOPMENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
    if(WIN32)
        add_custom_command(TARGET ${host} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:glfw>" "$<TARGET_FILE_DIR:${host}>"
            COMMENT "Copying GLFW runtime")
    endif()
    if(WIN32 AND MSVC)
        target_link_options(${host} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    endif()
endfunction()

azure_editor_application(AzureRender)
azure_link_plugins(AzureRender Editor ${AZURE_EDITOR_PLUGINS})
azure_link_plugins(AzureRender Runtime ${AZURE_RUNTIME_PLUGINS})
include(src/app/cmake/HostViewTargets.cmake)
include(src/extensions/RenderPipelineTargets.cmake)

add_executable(AzurePlayer src/player/main.cpp)
target_link_libraries(AzurePlayer PRIVATE AzurePlayerHost)
azure_link_plugins(AzurePlayer Runtime ${AZURE_RUNTIME_PLUGINS})
add_dependencies(AzurePlayer AzureRuntimeShaders)

if(BUILD_TESTING)
    # Same application entry point. Link it against an empty catalog as a
    # positive isolation test without changing the active build configuration.
    azure_editor_application(AzureEditorBare EXCLUDE_FROM_ALL)
    azure_link_plugins(AzureEditorBare Editor)
    azure_link_plugins(AzureEditorBare Runtime)
endif()

if(MINGW)
    get_filename_component(MINGW_RUNTIME_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(AZURERENDER_MINGW_RUNTIME_FILES "")
    foreach(runtime_dll libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
        if(EXISTS "${MINGW_RUNTIME_DIR}/${runtime_dll}")
            list(APPEND AZURERENDER_MINGW_RUNTIME_FILES
                "${MINGW_RUNTIME_DIR}/${runtime_dll}")
            add_custom_command(
                TARGET AzureRender
                POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                        "${MINGW_RUNTIME_DIR}/${runtime_dll}"
                        "$<TARGET_FILE_DIR:AzureRender>"
                COMMENT "Copying ${runtime_dll}"
            )
        endif()
    endforeach()
endif()

set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT AzureRender)

set_target_properties(AzureRender PROPERTIES INSTALL_RPATH "$ORIGIN")

target_sources(AzureRenderHost PRIVATE src/app/ProjectCenterHost.cpp)

if(WIN32)
    add_executable(AzureGameLauncher WIN32 src/launcher/main.cpp)
    set_property(TARGET AzureGameLauncher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_libraries(AzureGameLauncher PRIVATE nlohmann_json::nlohmann_json shell32 ole32 uuid)
endif()

target_sources(AzurePlatform PRIVATE src/platform/WindowIcon.cpp)

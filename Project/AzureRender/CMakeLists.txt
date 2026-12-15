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
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/.cmake/api/v1/query")
file(WRITE "${CMAKE_BINARY_DIR}/.cmake/api/v1/query/codemodel-v2" "")
include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC does not enable C++ unwind semantics by default. Without /EHsc every
# try/catch in the codebase and in the test executables is inert, so a thrown
# exception terminates the process instead of being caught. This must apply to
# all targets, not just the renderer, because the tests assert on error paths.
if(MSVC)
    add_compile_options(/EHsc /utf-8)
endif()

# Ninja tracks header dependencies on MSVC by matching the /showIncludes
# prefix recorded at compiler-detection time against the compiler's actual
# output bytes. On a localized toolchain the recorded prefix can diverge from
# reality (wrong code page during the probe), and then every header edit
# silently fails to trigger a rebuild; stale objects crash against new struct
# layouts at runtime. Probe the compiler here and compare byte-exactly so the
# misconfiguration is loud instead of corrupting objects.
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
    set(_azr_probe_dir
        "${CMAKE_BINARY_DIR}/CMakeFiles/AzureRenderShowIncludesProbe")
    file(WRITE "${_azr_probe_dir}/foo.h" "\n")
    file(WRITE "${_azr_probe_dir}/main.c" "#include \"foo.h\"\n")
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c main.c
        WORKING_DIRECTORY "${_azr_probe_dir}"
        OUTPUT_VARIABLE _azr_probe_out
        ERROR_VARIABLE _azr_probe_out
        RESULT_VARIABLE _azr_probe_result
        ENCODING NONE
    )
    string(FIND "${_azr_probe_out}" "foo.h" _azr_probe_has_include)
    string(FIND
        "${_azr_probe_out}"
        "${CMAKE_CXX_CL_SHOWINCLUDES_PREFIX}"
        _azr_prefix_pos)
    if(_azr_probe_result EQUAL 0 AND _azr_probe_has_include GREATER_EQUAL 0
       AND ("${CMAKE_CXX_CL_SHOWINCLUDES_PREFIX}" STREQUAL ""
            OR _azr_prefix_pos LESS 0))
        message(
            WARNING
            "Ninja header-dependency tracking is broken in this build tree: "
            "the recorded /showIncludes prefix does not match the compiler's "
            "output. Run 'python tools/fix_msvc_deps_prefix.py "
            "${CMAKE_BINARY_DIR}' and configure again, or expect stale "
            "objects after header edits.")
    endif()
    unset(_azr_probe_dir)
    unset(_azr_probe_out)
    unset(_azr_probe_result)
    unset(_azr_probe_has_include)
    unset(_azr_prefix_pos)
endif()

find_package(assimp 6.0.4 EXACT CONFIG REQUIRED)
find_package(TIFF REQUIRED)
find_package(pugixml CONFIG REQUIRED)
if(MSVC)
    set_source_files_properties(src/assets/image/SvgCodec.cpp PROPERTIES COMPILE_OPTIONS "/wd4702")
endif()
find_package(WebP CONFIG REQUIRED)
find_package(FLAC CONFIG REQUIRED)
find_package(Vorbis CONFIG REQUIRED)
find_package(mp3lame CONFIG REQUIRED)
find_package(Opus CONFIG REQUIRED)
find_package(OpusFile CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(zstd CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
find_package(ozz CONFIG REQUIRED)
find_package(manifold 3.5.2 EXACT CONFIG REQUIRED)
find_package(sol2 CONFIG REQUIRED)
find_package(Lua 5.4 EXACT REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_target(AzureEngineContracts ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/write_engine_contracts.py"
        --source "${CMAKE_CURRENT_SOURCE_DIR}"
        --manifest "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
        --output "${CMAKE_CURRENT_BINARY_DIR}/contracts"
    COMMENT "Generating verified engine interface snapshots and schemas"
    VERBATIM)
if(BUILD_TESTING)
    add_test(NAME AzureTools.EvolutionCoverage COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_evolution_coverage.py")
    add_test(NAME AzureTools.EngineContracts COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_engine_contracts.py")
    add_test(NAME AzureEngine.ContractsSnapshot COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/write_engine_contracts.py"
        --verify --output "${CMAKE_CURRENT_BINARY_DIR}/contracts")
    set(AZURE_EVOLUTION_COVERAGE_BUILD_DIR "" CACHE PATH
        "Additional configuration of this source tree with all historical test features enabled")
    set(azure_coverage_build "${CMAKE_BINARY_DIR}")
    if(AZURE_EVOLUTION_COVERAGE_BUILD_DIR)
        load_cache("${AZURE_EVOLUTION_COVERAGE_BUILD_DIR}" READ_WITH_PREFIX azure_coverage_ CMAKE_HOME_DIRECTORY)
        if(NOT azure_coverage_CMAKE_HOME_DIRECTORY STREQUAL CMAKE_SOURCE_DIR)
            message(FATAL_ERROR "Evolution coverage requires a build configured from this source tree")
        endif()
        set(azure_coverage_build "${AZURE_EVOLUTION_COVERAGE_BUILD_DIR}")
    endif()
    add_test(NAME AzureEngine.EvolutionCoverage COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_evolution_coverage.py"
        --manifest "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
        --evidence "${CMAKE_CURRENT_BINARY_DIR}/evolution-coverage"
        --build-dir "${azure_coverage_build}" --configuration "$<CONFIG>"
        --historical-policy committed-content)
    set_tests_properties(AzureEngine.EvolutionCoverage PROPERTIES RUN_SERIAL TRUE TIMEOUT 300)
endif()
find_package(RmlUi CONFIG REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)
find_package(Vulkan REQUIRED COMPONENTS glslc)
find_program(AZURE_SPIRV_VAL_EXECUTABLE NAMES spirv-val spirv-val.exe
    HINTS "$ENV{VULKAN_SDK}/Bin" "${Vulkan_INCLUDE_DIR}/../Bin" REQUIRED)
find_package(directxtex CONFIG REQUIRED)
find_package(Ktx CONFIG REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(OpenEXR CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)

# Dear ImGui integration.
#
# Windows MinGW builds cannot link the vcpkg `x64-windows` (MSVC) imgui static
# library because the C++ name mangling schemes are incompatible. The project
# therefore compiles the vendored imgui sources under `third_party/imgui` so the
# library always uses the same ABI as the project compiler. When the vendored
# sources are absent, the vcpkg imgui package is used as a fallback.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui.cpp")
    add_library(azure_imgui STATIC
        third_party/imgui/imgui.cpp
        third_party/imgui/imgui_draw.cpp
        third_party/imgui/imgui_tables.cpp
        third_party/imgui/imgui_widgets.cpp
        third_party/imgui/backends/imgui_impl_glfw.cpp
        third_party/imgui/backends/imgui_impl_vulkan.cpp
    )
    target_include_directories(
        azure_imgui
        PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends"
    )
    target_compile_features(azure_imgui PUBLIC cxx_std_17)
    target_compile_definitions(azure_imgui PUBLIC GLFW_INCLUDE_VULKAN IMGUI_USE_WCHAR32)
    target_link_libraries(azure_imgui PUBLIC Vulkan::Vulkan glfw)
    add_library(imgui::imgui ALIAS azure_imgui)
else()
    find_package(imgui CONFIG QUIET)
    if(NOT TARGET imgui::imgui)
        find_path(IMGUI_INCLUDE_DIR imgui.h PATH_SUFFIXES imgui)
        find_library(IMGUI_LIBRARY NAMES imgui)
        if(IMGUI_INCLUDE_DIR AND IMGUI_LIBRARY)
            add_library(imgui::imgui UNKNOWN IMPORTED)
            find_library(IMGUI_STB_LIBRARY NAMES stb)
            set_target_properties(
                imgui::imgui
                PROPERTIES
                    IMPORTED_LOCATION "${IMGUI_LIBRARY}"
                    INTERFACE_INCLUDE_DIRECTORIES "${IMGUI_INCLUDE_DIR}"
            )
            if(IMGUI_STB_LIBRARY)
                set_property(
                    TARGET imgui::imgui APPEND PROPERTY
                    INTERFACE_LINK_LIBRARIES "${IMGUI_STB_LIBRARY}")
            endif()
        endif()
    endif()
endif()
find_path(TINYGLTF_INCLUDE_DIR tiny_gltf.h REQUIRED)
find_path(STB_INCLUDE_DIR stb_easy_font.h PATH_SUFFIXES stb REQUIRED)

set(SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(SHADER_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
option(AZURE_ENABLE_BATCHED_SHADOW_BOUNDS "Enable eight-tile shadow workgroups" ON)
set_property(SOURCE src/scenes/CharacterSceneRenderer.cpp APPEND PROPERTY COMPILE_DEFINITIONS "$<$<BOOL:${AZURE_ENABLE_BATCHED_SHADOW_BOUNDS}>:AZURE_BATCHED_SHADOW_BOUNDS=1>")
if(MSVC)
    # Debug symbols can exceed the standard COFF section index in this translation unit.
    set_property(SOURCE src/scenes/CharacterSceneRenderer.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<CONFIG:Debug>:/bigobj>")
endif()
option(AZURE_ENABLE_SURFACE_RADIANCE_REUSE "Enable experimental same-frame surface-radiance reuse" OFF)
option(AZURE_ENABLE_SHADOW_HISTORY "Enable experimental temporal shadow visibility history" OFF)
if(AZURE_ENABLE_SHADOW_HISTORY AND AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    message(FATAL_ERROR "Shadow history and surface radiance require independent qualification")
endif()
option(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS "Enable intrusive radiance consumption counters" OFF)
option(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION "Enable experimental validated radiance consumer selection" OFF)
if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION AND NOT AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    message(FATAL_ERROR "Radiance frame selection requires AZURE_ENABLE_SURFACE_RADIANCE_REUSE")
endif()
if(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS AND NOT AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    message(FATAL_ERROR "Radiance diagnostics require AZURE_ENABLE_SURFACE_RADIANCE_REUSE")
endif()
set_property(SOURCE src/scenes/CharacterSceneRenderer.cpp src/app/AzureRenderApp.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS "$<$<BOOL:${AZURE_ENABLE_SURFACE_RADIANCE_REUSE}>:AZURE_SURFACE_RADIANCE_PROGRAMS=1>"
    "$<$<BOOL:${AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS}>:AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1>"
    "$<$<BOOL:${AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION}>:AZURE_SURFACE_RADIANCE_FRAME_SELECTION=1>"
    "$<$<BOOL:${AZURE_ENABLE_SHADOW_HISTORY}>:AZURE_SHADOW_HISTORY_PROGRAMS=1>")
option(AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION "Enable experimental default-isolation material specialization" OFF)
option(AZURE_ENABLE_COMPUTED_MATERIAL_VIEW "Build experimental same-frame material view variants" OFF)
set(AZURE_COMPUTED_MATERIAL_VIEW_PROFILE "clipmap-probe-field-object-shadows" CACHE STRING "Computed material view shader profile")
set_property(CACHE AZURE_COMPUTED_MATERIAL_VIEW_PROFILE PROPERTY STRINGS all clipmap-probe-field-object-shadows)
if(NOT AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "all"
    AND NOT AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "clipmap-probe-field-object-shadows")
    message(FATAL_ERROR "Unsupported computed material view profile: ${AZURE_COMPUTED_MATERIAL_VIEW_PROFILE}")
endif()
set(AZURE_COMPUTED_MATERIAL_VIEW_AVAILABLE OFF)
set(AZURE_COMPUTED_MATERIAL_VIEW_ALL_PROGRAMS OFF)
set(AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS OFF)
if(AZURE_ENABLE_COMPUTED_MATERIAL_VIEW AND NOT AZURE_ENABLE_SURFACE_RADIANCE_REUSE
    AND NOT AZURE_ENABLE_SHADOW_HISTORY AND NOT AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION)
    set(AZURE_COMPUTED_MATERIAL_VIEW_AVAILABLE ON)
    set_property(SOURCE src/scenes/CharacterSceneRenderer.cpp src/app/AzureRenderApp.cpp src/app/AzureRenderDevice.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS=1)
    if(AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "clipmap-probe-field-object-shadows")
        set(AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS ON)
        set_property(SOURCE src/scenes/CharacterSceneRenderer.cpp APPEND PROPERTY
            COMPILE_DEFINITIONS AZURE_COMPUTED_MATERIAL_VIEW_CLIPMAP_PROBE_FIELD_OBJECT_SHADOWS=1)
    else()
        set(AZURE_COMPUTED_MATERIAL_VIEW_ALL_PROGRAMS ON)
    endif()
endif()

include(cmake/AzureShaderPrograms.cmake)

compile_shader("${SHADER_SOURCE_DIR}/editor_ui.frag")
if(AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION)
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_validation.frag")
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_selection_commit.comp")
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_selection_commit.comp" DEFINES AZURE_SURFACE_RADIANCE_DRAW_SELECTION=1 OUTPUT_NAME surface_radiance_draw_commit.comp)
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 AZURE_SURFACE_RADIANCE_FAST_PROBE=1 OUTPUT_NAME surface_radiance_fast_probe.frag)
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_depth_copy.vert")
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_depth_copy.frag")
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_validation.frag" DEFINES AZURE_SURFACE_RADIANCE_PROBE=1 OUTPUT_NAME surface_radiance_validation_probe.frag)
endif()
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.vert")
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag")
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 OUTPUT_NAME surface_radiance_consumer.frag)
if(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS)
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 OUTPUT_NAME surface_radiance_probe_stats.frag)
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 OUTPUT_NAME surface_radiance_consumer_stats.frag)
if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION)
compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 AZURE_SURFACE_RADIANCE_FAST_PROBE=1 AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 AZURE_SURFACE_RADIANCE_SPARSE_DIAGNOSTICS=1 AZURE_SURFACE_RADIANCE_CAPTURE_FAILURES=1 OUTPUT_NAME surface_radiance_capture_probe.frag)
endif()
endif()
endif()
compile_shader("${SHADER_SOURCE_DIR}/editor_ui.frag" DEFINES AZURE_EDITOR_SRGB=1 OUTPUT_NAME editor_ui_srgb.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert")
compile_shader("${SHADER_SOURCE_DIR}/cull_indirect.comp")
compile_shader("${SHADER_SOURCE_DIR}/cull_indirect.comp"
    DEFINES AZURE_SURFACE_IDENTITIES=1 OUTPUT_NAME visibility_prototype.comp)
compile_shader(
    "${SHADER_SOURCE_DIR}/mesh.vert"
    DEFINES AZURE_COMPUTE_SKINNING=1
    OUTPUT_NAME mesh_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_SNAPSHOT_DEPTH=1 OUTPUT_NAME character_snapshot_depth.vert)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_SNAPSHOT_DEPTH=1 AZURE_COMPUTE_SKINNING=1 OUTPUT_NAME character_snapshot_depth_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag")
compile_shader("${SHADER_SOURCE_DIR}/reference_scene_depth.frag" DEFINES AZURE_REFERENCE_MATERIAL_UV=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1 AZURE_INDEPENDENT_COVERAGE=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_scene_depth.frag" DEFINES AZURE_REFERENCE_MATERIAL_UV=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1 AZURE_INDEPENDENT_COVERAGE=1 AZURE_BINDLESS=1 OUTPUT_NAME reference_scene_depth_bindless.frag)
foreach(_outline_compute IN ITEMS FALSE TRUE)
    foreach(_outline_indexed IN ITEMS FALSE TRUE)
        set(_outline_name reference_scene_outline_depth)
        set(_outline_defines AZURE_VIEW_SCALED_OUTLINE=1 AZURE_REFERENCE_CAMERA=1 AZURE_REFERENCE_SCENE_OUTLINE_DEPTH=1)
        if(_outline_compute)
            string(APPEND _outline_name "_compute")
            list(APPEND _outline_defines AZURE_COMPUTE_SKINNING=1)
        endif()
        if(_outline_indexed)
            string(APPEND _outline_name "_bindless")
            list(APPEND _outline_defines AZURE_BINDLESS=1)
        endif()
        compile_shader("${SHADER_SOURCE_DIR}/outline.vert" DEFINES ${_outline_defines} OUTPUT_NAME "${_outline_name}.vert")
    endforeach()
endforeach()
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_SNAPSHOT_DEPTH=1 AZURE_REFERENCE_CAMERA=1 AZURE_OBJECT_SHADOW=1 AZURE_REFERENCE_SCENE_VISIBILITY=1 OUTPUT_NAME character_snapshot_depth_visibility_reference_camera.vert)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_SNAPSHOT_DEPTH=1 AZURE_REFERENCE_CAMERA=1 AZURE_OBJECT_SHADOW=1 AZURE_REFERENCE_SCENE_VISIBILITY=1 AZURE_COMPUTE_SKINNING=1 OUTPUT_NAME character_snapshot_depth_visibility_compute_reference_camera.vert)
compile_shader("${SHADER_SOURCE_DIR}/reference_scene_depth.frag" DEFINES AZURE_REFERENCE_MATERIAL_UV=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1 AZURE_INDEPENDENT_COVERAGE=1 AZURE_REFERENCE_SCENE_VISIBILITY=1 OUTPUT_NAME reference_scene_visibility.frag)
compile_shader("${SHADER_SOURCE_DIR}/reference_scene_depth.frag" DEFINES AZURE_REFERENCE_MATERIAL_UV=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1 AZURE_INDEPENDENT_COVERAGE=1 AZURE_REFERENCE_SCENE_VISIBILITY=1 AZURE_BINDLESS=1 OUTPUT_NAME reference_scene_visibility_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag" DEFINES AZURE_SNAPSHOT_DEPTH=1 OUTPUT_NAME character_snapshot_depth.frag)
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag" DEFINES AZURE_SNAPSHOT_DEPTH=1 AZURE_BINDLESS=1 OUTPUT_NAME character_snapshot_depth_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag" DEFINES AZURE_SNAPSHOT_DEPTH=1 AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME character_snapshot_depth_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag" DEFINES AZURE_SNAPSHOT_DEPTH=1 AZURE_GEOMETRY_SAMPLES=1 AZURE_BINDLESS=1 OUTPUT_NAME character_snapshot_depth_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/shadow_filter_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/object_shadow_filter_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/shadow_history_clear.comp")
compile_shader("${SHADER_SOURCE_DIR}/shadow_history_ownership_test.vert")
compile_shader("${SHADER_SOURCE_DIR}/shadow_history_ownership_test.frag")
compile_shader("${SHADER_SOURCE_DIR}/screen_object_visibility.vert")
compile_shader("${SHADER_SOURCE_DIR}/screen_object_visibility.frag")
compile_shader("${SHADER_SOURCE_DIR}/shadow_bounds.comp")
if(AZURE_ENABLE_BATCHED_SHADOW_BOUNDS)
compile_shader("${SHADER_SOURCE_DIR}/shadow_bounds.comp" DEFINES AZURE_SHADOW_BOUNDS_BATCH=1 OUTPUT_NAME shadow_bounds_batch.comp)
endif()
compile_shader("${SHADER_SOURCE_DIR}/stable_key_sort.comp")
compile_shader("${SHADER_SOURCE_DIR}/conservative_occlusion.comp")
compile_shader("${SHADER_SOURCE_DIR}/predicate_draw_selection.comp")
compile_shader("${SHADER_SOURCE_DIR}/depth_prepass_test.vert")
compile_shader("${SHADER_SOURCE_DIR}/depth_prepass_test.frag")
compile_shader("${SHADER_SOURCE_DIR}/transparent_deform.comp")
compile_shader("${SHADER_SOURCE_DIR}/transparent_depth_keys.comp")
compile_shader("${SHADER_SOURCE_DIR}/transparent_index_scatter.comp")
compile_shader("${SHADER_SOURCE_DIR}/surface_response_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/sampled_texture_channels_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/material_output_precision_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/reference_clip_projection_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/reference_position_frame_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/reference_raster_projection_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert" OUTPUT_NAME reference_depth_frame.vert DEFINES AZURE_REFERENCE_DEPTH_POSITION_FRAME=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert" OUTPUT_NAME reference_depth_masked_frame.vert DEFINES AZURE_REFERENCE_DEPTH_POSITION_FRAME=1 AZURE_REFERENCE_DEPTH_MASKED=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert")
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.frag")
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert" OUTPUT_NAME reference_depth_masked.vert DEFINES AZURE_REFERENCE_DEPTH_MASKED=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.frag" OUTPUT_NAME reference_depth_masked.frag DEFINES AZURE_REFERENCE_DEPTH_MASKED=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.frag" OUTPUT_NAME reference_depth_ellipse.frag DEFINES AZURE_REFERENCE_DEPTH_MASKED=1 AZURE_REFERENCE_DEPTH_ELLIPSE=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1)
compile_shader("${SHADER_SOURCE_DIR}/material_uv_gradients_test.vert")
compile_shader("${SHADER_SOURCE_DIR}/material_uv_gradients_test.frag" DEFINES AZURE_FRAGMENT_QUAD_OPERATIONS=1)
compile_shader("${SHADER_SOURCE_DIR}/motion_projection_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/motion_pose_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/motion_vector.vert")
compile_shader("${SHADER_SOURCE_DIR}/motion_outline.vert")
compile_shader("${SHADER_SOURCE_DIR}/motion_vector.frag")
compile_shader("${SHADER_SOURCE_DIR}/temporal_copy.frag")
compile_shader("${SHADER_SOURCE_DIR}/temporal_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/temporal_resolve.frag" DEFINES AZURE_TEMPORAL_DISPLAY_MASK=1 OUTPUT_NAME temporal_display_resolve.frag)
compile_shader("${SHADER_SOURCE_DIR}/readonly_depth_test.vert")
compile_shader("${SHADER_SOURCE_DIR}/readonly_depth_test.frag")
compile_shader("${SHADER_SOURCE_DIR}/specialization_test.vert")
compile_shader("${SHADER_SOURCE_DIR}/specialization_test.frag")
compile_shader("${SHADER_SOURCE_DIR}/specialization_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/beauty_composition_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/irradiance_clipmap_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/octahedral_environment_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_probe_field_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_spatial_filter.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_signal_pyramid.comp" DEFINES AZURE_REFLECTION_PACKED=1 OUTPUT_NAME reflection_signal_pyramid_packed.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_signal_pyramid.comp" OUTPUT_NAME reflection_signal_pyramid_float.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_surface_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/depth_pyramid.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_reprojection.comp")
compile_shader("${SHADER_SOURCE_DIR}/projected_reflection_prepare.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_trace.comp" DEFINES AZURE_REFLECTION_PACKED=1 OUTPUT_NAME reflection_trace_packed.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_trace.comp" OUTPUT_NAME reflection_trace_float.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_temporal.comp" DEFINES AZURE_REFLECTION_PACKED=1 OUTPUT_NAME reflection_temporal_packed.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_temporal.comp" OUTPUT_NAME reflection_temporal_float.comp)
compile_shader("${SHADER_SOURCE_DIR}/depth_bias_test.frag")
compile_shader("${SHADER_SOURCE_DIR}/scene_instance_layout_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/color_grading_lut_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag" DEFINES AZURE_BINDLESS=1 OUTPUT_NAME character_depth_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OPAQUE_SNAPSHOT=1 OUTPUT_NAME character_snapshot.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OPAQUE_SNAPSHOT=1 AZURE_BINDLESS=1 OUTPUT_NAME character_snapshot_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_PROJECTED_HISTORY_LAYER=1 OUTPUT_NAME character_projected_history.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_PROJECTED_HISTORY_LAYER=1 AZURE_BINDLESS=1 OUTPUT_NAME character_projected_history_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME mesh_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_BINDLESS=1 OUTPUT_NAME mesh_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_OBJECT_SHADOW=1 OUTPUT_NAME mesh_object_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_OBJECT_SHADOW=1 AZURE_BINDLESS=1 OUTPUT_NAME mesh_object_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1  OUTPUT_NAME outline_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_VIEW_SCALED_OUTLINE=1 OUTPUT_NAME outline_view_scaled_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_VIEW_SCALED_OUTLINE=1 AZURE_BINDLESS=1 OUTPUT_NAME outline_view_scaled_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/background.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1  OUTPUT_NAME background_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/background.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_BINDLESS=1 OUTPUT_NAME background_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag")
compile_shader("${SHADER_SOURCE_DIR}/view_fog_surface.frag")
compile_shader("${SHADER_SOURCE_DIR}/view_fog_generate.comp")
compile_shader("${SHADER_SOURCE_DIR}/view_fog_surface.frag" DEFINES AZURE_FOG_SAMPLES=1 OUTPUT_NAME view_fog_surface_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 OUTPUT_NAME mesh_fog.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 AZURE_BINDLESS=1 OUTPUT_NAME mesh_fog_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME mesh_fog_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 AZURE_BINDLESS=1 AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME mesh_fog_bindless_samples.frag)
foreach(_projection_base IN ITEMS mesh mesh_object character_snapshot_depth)
    foreach(_projection_indexed IN ITEMS FALSE TRUE)
        foreach(_projection_compute IN ITEMS FALSE TRUE)
            set(_projection_name "${_projection_base}_projected")
            set(_projection_defines AZURE_PROJECTED_SURFACE=1)
            if(_projection_base STREQUAL "mesh_object")
                list(APPEND _projection_defines AZURE_OBJECT_SHADOW=1)
            elseif(_projection_base STREQUAL "character_snapshot_depth")
                list(APPEND _projection_defines AZURE_SNAPSHOT_DEPTH=1)
            endif()
            if(_projection_indexed)
                string(APPEND _projection_name "_bindless")
                list(APPEND _projection_defines AZURE_BINDLESS=1)
            endif()
            if(_projection_compute)
                string(APPEND _projection_name "_compute")
                list(APPEND _projection_defines AZURE_COMPUTE_SKINNING=1)
            endif()
            compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES ${_projection_defines} OUTPUT_NAME "${_projection_name}.vert")
        endforeach()
    endforeach()
endforeach()
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_OBJECT_SHADOW=1 OUTPUT_NAME mesh_object.vert)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_OBJECT_SHADOW=1 AZURE_COMPUTE_SKINNING=1 OUTPUT_NAME mesh_object_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OBJECT_SHADOW=1 OUTPUT_NAME mesh_object.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OBJECT_SHADOW=1 AZURE_BINDLESS=1 OUTPUT_NAME mesh_object_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OBJECT_SHADOW=1 AZURE_OPAQUE_SNAPSHOT=1 OUTPUT_NAME character_snapshot_object.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OBJECT_SHADOW=1 AZURE_BINDLESS=1 AZURE_OPAQUE_SNAPSHOT=1 OUTPUT_NAME character_snapshot_object_bindless.frag)
foreach(_hair_object IN ITEMS 0 1)
    foreach(_hair_indexed IN ITEMS 0 1)
        set(_hair_defines AZURE_HAIR_PIXEL_INTEGRAL=1)
        set(_hair_suffix "")
        if(_hair_object)
            list(APPEND _hair_defines AZURE_OBJECT_SHADOW=1)
            string(APPEND _hair_suffix "_object")
        endif()
        if(_hair_indexed)
            list(APPEND _hair_defines AZURE_BINDLESS=1)
            string(APPEND _hair_suffix "_bindless")
        endif()
        compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_hair_defines} OUTPUT_NAME "mesh_integral${_hair_suffix}.frag")
        compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_hair_defines} AZURE_OPAQUE_SNAPSHOT=1 OUTPUT_NAME "character_snapshot_integral${_hair_suffix}.frag")
    endforeach()
endforeach()
compile_shader(
    "${SHADER_SOURCE_DIR}/mesh.frag"
    DEFINES AZURE_BINDLESS=1
    OUTPUT_NAME mesh_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline.vert")
compile_shader(
    "${SHADER_SOURCE_DIR}/outline.vert"
    DEFINES AZURE_COMPUTE_SKINNING=1
    OUTPUT_NAME outline_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/outline.frag")
compile_shader("${SHADER_SOURCE_DIR}/outline.vert" DEFINES AZURE_VIEW_SCALED_OUTLINE=1 OUTPUT_NAME outline_view_scaled.vert)
compile_shader("${SHADER_SOURCE_DIR}/outline.vert" DEFINES AZURE_VIEW_SCALED_OUTLINE=1 AZURE_BINDLESS=1 OUTPUT_NAME outline_view_scaled_bindless.vert)
compile_shader("${SHADER_SOURCE_DIR}/outline.vert" DEFINES AZURE_VIEW_SCALED_OUTLINE=1 AZURE_COMPUTE_SKINNING=1 OUTPUT_NAME outline_view_scaled_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/outline.vert" DEFINES AZURE_VIEW_SCALED_OUTLINE=1 AZURE_COMPUTE_SKINNING=1 AZURE_BINDLESS=1 OUTPUT_NAME outline_view_scaled_compute_bindless.vert)
compile_shader("${SHADER_SOURCE_DIR}/outline.frag" DEFINES AZURE_VIEW_SCALED_OUTLINE=1 OUTPUT_NAME outline_view_scaled.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline.frag" DEFINES AZURE_VIEW_SCALED_OUTLINE=1 AZURE_BINDLESS=1 OUTPUT_NAME outline_view_scaled_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline_depth.frag")
compile_shader("${SHADER_SOURCE_DIR}/outline_depth.frag" DEFINES AZURE_BINDLESS=1 OUTPUT_NAME outline_depth_bindless.frag)
foreach(_snapshot_object "" "_object")
    foreach(_snapshot_bindless "" "_bindless")
        set(_snapshot_defines AZURE_GEOMETRY_SAMPLES=1 AZURE_OPAQUE_SNAPSHOT=1)
        if(_snapshot_object)
            list(APPEND _snapshot_defines AZURE_OBJECT_SHADOW=1)
        endif()
        if(_snapshot_bindless)
            list(APPEND _snapshot_defines AZURE_BINDLESS=1)
        endif()
        compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_snapshot_defines} OUTPUT_NAME "character_snapshot${_snapshot_object}${_snapshot_bindless}_samples.frag")
    endforeach()
endforeach()
compile_shader("${SHADER_SOURCE_DIR}/outline_depth.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME outline_depth_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline_depth.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_BINDLESS=1 OUTPUT_NAME outline_depth_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline_mask.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME outline_mask_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/outline_mask.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 AZURE_BINDLESS=1 OUTPUT_NAME outline_mask_bindless_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/sampled_upload_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/outline_mask.frag")
compile_shader("${SHADER_SOURCE_DIR}/multisample_probe.vert")
compile_shader("${SHADER_SOURCE_DIR}/multisample_probe.frag")
compile_shader("${SHADER_SOURCE_DIR}/scene_multisample_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/scene_multisample_resolve.frag" DEFINES AZURE_DISPLAY_MASK=1 OUTPUT_NAME scene_multisample_display_resolve.frag)
compile_shader("${SHADER_SOURCE_DIR}/scene_multisample_probe.frag")
compile_shader("${SHADER_SOURCE_DIR}/outline_mask.frag" DEFINES AZURE_BINDLESS=1 OUTPUT_NAME outline_mask_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_OUTLINE_MASK=1 OUTPUT_NAME outline_mask.vert)
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_OUTLINE_MASK=1 AZURE_COMPUTE_SKINNING=1 OUTPUT_NAME outline_mask_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/background.vert")
compile_shader("${SHADER_SOURCE_DIR}/opaque_ssr_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/unlit_blend_early.frag")
compile_shader("${SHADER_SOURCE_DIR}/unlit_blend_early.frag" DEFINES AZURE_BINDLESS=1 OUTPUT_NAME unlit_blend_early_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/background.frag")
compile_shader(
    "${SHADER_SOURCE_DIR}/background.frag"
    DEFINES AZURE_BINDLESS=1
    OUTPUT_NAME background_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/shadow.vert")
compile_shader(
    "${SHADER_SOURCE_DIR}/shadow.vert"
    DEFINES AZURE_COMPUTE_SKINNING=1
    OUTPUT_NAME shadow_compute.vert)
compile_shader("${SHADER_SOURCE_DIR}/shadow.frag")
compile_shader(
    "${SHADER_SOURCE_DIR}/shadow.frag"
    DEFINES AZURE_BINDLESS=1
    OUTPUT_NAME shadow_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/inner_outline.vert")
compile_shader("${SHADER_SOURCE_DIR}/monochrome_screen_noise.frag")
compile_shader("${SHADER_SOURCE_DIR}/opening_blackout.frag")
compile_shader("${SHADER_SOURCE_DIR}/opening_chromatic.frag")
compile_shader("${SHADER_SOURCE_DIR}/opening_screen_move.frag")
compile_shader("${SHADER_SOURCE_DIR}/opening_glitch.frag")
compile_shader("${SHADER_SOURCE_DIR}/inner_outline.frag")
compile_shader("${SHADER_SOURCE_DIR}/inner_outline.frag"
    DEFINES AZURE_SHOWCASE_DISPLAY=1
    OUTPUT_NAME inner_outline_showcase.frag)
compile_shader("${SHADER_SOURCE_DIR}/hud.vert")
compile_shader("${SHADER_SOURCE_DIR}/hud.frag")
compile_shader("${SHADER_SOURCE_DIR}/game-ui.vert")
compile_shader("${SHADER_SOURCE_DIR}/game-ui.frag")
compile_shader("${SHADER_SOURCE_DIR}/blackhole.vert")
compile_shader("${SHADER_SOURCE_DIR}/blackhole.frag")
compile_shader("${SHADER_SOURCE_DIR}/pathtracing.comp")
compile_shader("${SHADER_SOURCE_DIR}/pathtracing.frag")
compile_shader("${SHADER_SOURCE_DIR}/sky.frag")
compile_shader("${SHADER_SOURCE_DIR}/blackhole_taa.frag")
compile_shader(
    "${SHADER_SOURCE_DIR}/blackhole_taa.frag"
    DEFINES AZURE_COMPUTE_BLOOM=1
    OUTPUT_NAME blackhole_taa_compute.frag)
compile_shader("${SHADER_SOURCE_DIR}/blackhole_composite.frag")
compile_shader("${SHADER_SOURCE_DIR}/clear.comp")
compile_shader("${SHADER_SOURCE_DIR}/view_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/spatial_antialiasing.frag")
compile_shader("${SHADER_SOURCE_DIR}/fsr1_easu.frag")
compile_shader("${SHADER_SOURCE_DIR}/fsr1_rcas.frag")
compile_shader("${SHADER_SOURCE_DIR}/bloom_downsample.comp")
compile_shader("${SHADER_SOURCE_DIR}/bloom_composite.comp")
compile_shader("${SHADER_SOURCE_DIR}/ibl_prefilter.comp")
compile_shader("${SHADER_SOURCE_DIR}/skin.comp")
compile_shader("${SHADER_SOURCE_DIR}/specular_ramp_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/irradiance_query_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/irradiance_grid_test.comp")
# Optional scene resources derive from the existing material program matrix.
get_property(_clipmap_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_clipmap_base IN LISTS _clipmap_base_programs)
    string(JSON _clipmap_source GET "${_clipmap_base}" source)
    if(NOT _clipmap_source STREQUAL "mesh.frag")
        continue()
    endif()
    string(JSON _clipmap_output GET "${_clipmap_base}" output)
    string(REGEX REPLACE "\\.frag\\.spv$" "_clipmap.frag" _clipmap_output "${_clipmap_output}")
    set(_clipmap_defines AZURE_IRRADIANCE_CLIPMAP=1)
    string(JSON _clipmap_define_count LENGTH "${_clipmap_base}" defines)
    if(_clipmap_define_count GREATER 0)
        math(EXPR _clipmap_define_last "${_clipmap_define_count}-1")
        foreach(_clipmap_define_index RANGE 0 ${_clipmap_define_last})
            string(JSON _clipmap_define GET "${_clipmap_base}" defines ${_clipmap_define_index})
            list(APPEND _clipmap_defines "${_clipmap_define}")
        endforeach()
    endif()
    if("AZURE_VIEW_FOG=1" IN_LIST _clipmap_defines)
        continue()
    endif()
    compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_clipmap_defines} OUTPUT_NAME "${_clipmap_output}")
endforeach()
get_property(_field_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_field_base IN LISTS _field_base_programs)
    string(JSON _field_source GET "${_field_base}" source)
    if(NOT _field_source STREQUAL "mesh.frag")
        continue()
    endif()
    string(JSON _field_output GET "${_field_base}" output)
    string(REGEX REPLACE "\\.frag\\.spv$" "_field.frag" _field_output "${_field_output}")
    set(_field_defines AZURE_PROBE_FIELD=1)
    string(JSON _field_define_count LENGTH "${_field_base}" defines)
    if(_field_define_count GREATER 0)
        math(EXPR _field_define_last "${_field_define_count}-1")
        foreach(_field_define_index RANGE 0 ${_field_define_last})
            string(JSON _field_define GET "${_field_base}" defines ${_field_define_index})
            list(APPEND _field_defines "${_field_define}")
        endforeach()
    endif()
    if("AZURE_VIEW_FOG=1" IN_LIST _field_defines)
        continue()
    endif()
    compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_field_defines} OUTPUT_NAME "${_field_output}")
endforeach()
# Fully covered ordinary surfaces use a separate early-depth program family.
get_property(_early_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_early_base IN LISTS _early_base_programs)
    string(JSON _early_source GET "${_early_base}" source)
    if(NOT _early_source STREQUAL "mesh.frag")
        continue()
    endif()
    set(_early_defines AZURE_ORDINARY_EARLY_DEPTH=1)
    string(JSON _early_count LENGTH "${_early_base}" defines)
    if(_early_count GREATER 0)
        math(EXPR _early_last "${_early_count}-1")
        foreach(_early_index RANGE 0 ${_early_last})
            string(JSON _early_define GET "${_early_base}" defines ${_early_index})
            list(APPEND _early_defines "${_early_define}")
        endforeach()
    endif()
    if("AZURE_GEOMETRY_SAMPLES=1" IN_LIST _early_defines
        OR "AZURE_HAIR_PIXEL_INTEGRAL=1" IN_LIST _early_defines
        OR "AZURE_VIEW_FOG=1" IN_LIST _early_defines)
        continue()
    endif()
    string(JSON _early_output GET "${_early_base}" output)
    string(REGEX REPLACE "\\.frag\\.spv$" "_early.frag" _early_output "${_early_output}")
    compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_early_defines} OUTPUT_NAME "${_early_output}")
endforeach()
# Explicit material lighting policies have an isolated program family.
get_property(_lighting_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_lighting_base IN LISTS _lighting_base_programs)
    string(JSON _lighting_source GET "${_lighting_base}" source)
    if(NOT _lighting_source STREQUAL "mesh.frag")
        continue()
    endif()
    string(JSON _lighting_output GET "${_lighting_base}" output)
    string(REGEX REPLACE "\\.frag\\.spv$" "_lighting.frag" _lighting_output "${_lighting_output}")
    set(_lighting_defines AZURE_EXTENDED_MATERIAL_LIGHTING=1)
    string(JSON _lighting_define_count LENGTH "${_lighting_base}" defines)
    if(_lighting_define_count GREATER 0)
        math(EXPR _lighting_define_last "${_lighting_define_count}-1")
        foreach(_lighting_define_index RANGE 0 ${_lighting_define_last})
            string(JSON _lighting_define GET "${_lighting_base}" defines ${_lighting_define_index})
            list(APPEND _lighting_defines "${_lighting_define}")
        endforeach()
    endif()
    if("AZURE_VIEW_FOG=1" IN_LIST _lighting_defines)
        continue()
    endif()
    compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_lighting_defines} OUTPUT_NAME "${_lighting_output}")
endforeach()
# Independent coverage is isolated from every existing default program.
get_property(_coverage_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_coverage_base IN LISTS _coverage_base_programs)
    string(JSON _coverage_source GET "${_coverage_base}" source)
    if(NOT _coverage_source MATCHES "^(mesh|character_depth|shadow|outline|outline_depth|outline_mask)\\.frag$")
        continue()
    endif()
    string(JSON _coverage_output GET "${_coverage_base}" output)
    string(REGEX REPLACE "\\.frag\\.spv$" "_coverage.frag" _coverage_output "${_coverage_output}")
    set(_coverage_defines AZURE_INDEPENDENT_COVERAGE=1)
    string(JSON _coverage_count LENGTH "${_coverage_base}" defines)
    if(_coverage_count GREATER 0)
        math(EXPR _coverage_last "${_coverage_count}-1")
        foreach(_coverage_index RANGE 0 ${_coverage_last})
            string(JSON _coverage_define GET "${_coverage_base}" defines ${_coverage_index})
            list(APPEND _coverage_defines "${_coverage_define}")
        endforeach()
    endif()
    if("AZURE_VIEW_FOG=1" IN_LIST _coverage_defines)
        continue()
    endif()
    compile_shader("${SHADER_SOURCE_DIR}/${_coverage_source}" DEFINES ${_coverage_defines} OUTPUT_NAME "${_coverage_output}")
endforeach()
# Default isolation is prepared only for main, single-sample early-depth programs.
get_property(_isolation_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
if(NOT AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION)
    set(_isolation_base_programs)
endif()
foreach(_isolation_base IN LISTS _isolation_base_programs)
    string(JSON _isolation_source GET "${_isolation_base}" source)
    string(JSON _isolation_output GET "${_isolation_base}" output)
    if(NOT _isolation_source STREQUAL "mesh.frag"
        OR NOT _isolation_output MATCHES "^mesh.*_early(_lighting)?(_coverage)?\\.frag\\.spv$")
        continue()
    endif()
    set(_isolation_defines AZURE_STATIC_ISOLATION=1)
    string(JSON _isolation_count LENGTH "${_isolation_base}" defines)
    if(_isolation_count GREATER 0)
        math(EXPR _isolation_last "${_isolation_count}-1")
        foreach(_isolation_index RANGE 0 ${_isolation_last})
            string(JSON _isolation_define GET "${_isolation_base}" defines ${_isolation_index})
            list(APPEND _isolation_defines "${_isolation_define}")
        endforeach()
    endif()
    string(REGEX REPLACE "\\.frag\\.spv$" "_isolation0.frag" _isolation_output "${_isolation_output}")
    compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_isolation_defines} OUTPUT_NAME "${_isolation_output}")
endforeach()
if(AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
get_property(_radiance_bases GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_radiance_base IN LISTS _radiance_bases)
    string(JSON _radiance_source GET "${_radiance_base}" source)
    string(JSON _radiance_output GET "${_radiance_base}" output)
    string(JSON _radiance_count LENGTH "${_radiance_base}" defines)
    set(_radiance_defines)
    if(_radiance_count GREATER 0)
        math(EXPR _radiance_last "${_radiance_count}-1")
        foreach(_radiance_index RANGE 0 ${_radiance_last})
            string(JSON _radiance_define GET "${_radiance_base}" defines ${_radiance_index})
            list(APPEND _radiance_defines "${_radiance_define}")
        endforeach()
    endif()
    set(_radiance_selected FALSE)
    if(_radiance_source STREQUAL "mesh.vert" AND NOT "AZURE_SNAPSHOT_DEPTH=1" IN_LIST _radiance_defines AND NOT "AZURE_OUTLINE_MASK=1" IN_LIST _radiance_defines)
        set(_radiance_selected TRUE)
    elseif(_radiance_source STREQUAL "mesh.frag" AND "AZURE_ORDINARY_EARLY_DEPTH=1" IN_LIST _radiance_defines AND NOT "AZURE_EXTENDED_MATERIAL_LIGHTING=1" IN_LIST _radiance_defines AND NOT "AZURE_INDEPENDENT_COVERAGE=1" IN_LIST _radiance_defines AND NOT "AZURE_GEOMETRY_SAMPLES=1" IN_LIST _radiance_defines AND NOT "AZURE_VIEW_FOG=1" IN_LIST _radiance_defines)
        set(_radiance_selected TRUE)
    endif()
    if(_radiance_selected AND NOT "AZURE_STATIC_ISOLATION=1" IN_LIST _radiance_defines)
        string(REGEX REPLACE "\\.spv$" "" _radiance_output "${_radiance_output}")
        string(REGEX REPLACE "\\.(vert|frag)$" "_radiance.\\1" _radiance_output "${_radiance_output}")
        compile_shader("${SHADER_SOURCE_DIR}/${_radiance_source}" DEFINES ${_radiance_defines} AZURE_SURFACE_RADIANCE_REUSE=1 OUTPUT_NAME "${_radiance_output}")
        if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION AND _radiance_source STREQUAL "mesh.frag" AND NOT "AZURE_OPAQUE_SNAPSHOT=1" IN_LIST _radiance_defines)
            string(REPLACE "_radiance.frag" "_radiance_fast.frag" _radiance_fast_output "${_radiance_output}")
            compile_shader("${SHADER_SOURCE_DIR}/${_radiance_source}" DEFINES ${_radiance_defines} AZURE_SURFACE_RADIANCE_REUSE=1 AZURE_SURFACE_RADIANCE_FAST=1 OUTPUT_NAME "${_radiance_fast_output}")
        endif()
        if(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS AND _radiance_source STREQUAL "mesh.frag")
            string(REPLACE "_radiance.frag" "_radiance_stats.frag" _radiance_stats_output "${_radiance_output}")
            set(_radiance_stats_sampling)
            if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION)
                list(APPEND _radiance_stats_sampling AZURE_SURFACE_RADIANCE_SPARSE_DIAGNOSTICS=1)
                if(NOT "AZURE_OPAQUE_SNAPSHOT=1" IN_LIST _radiance_defines)
                    string(REPLACE "_radiance_fast.frag" "_radiance_fast_stats.frag" _radiance_fast_stats_output "${_radiance_fast_output}")
                    compile_shader("${SHADER_SOURCE_DIR}/${_radiance_source}" DEFINES ${_radiance_defines} AZURE_SURFACE_RADIANCE_REUSE=1 AZURE_SURFACE_RADIANCE_FAST=1 AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 AZURE_SURFACE_RADIANCE_SPARSE_DIAGNOSTICS=1 AZURE_SURFACE_RADIANCE_CAPTURE_FAILURES=1 OUTPUT_NAME "${_radiance_fast_stats_output}")
                endif()
            endif()
            compile_shader("${SHADER_SOURCE_DIR}/${_radiance_source}" DEFINES ${_radiance_defines} ${_radiance_stats_sampling} AZURE_SURFACE_RADIANCE_REUSE=1 AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 OUTPUT_NAME "${_radiance_stats_output}")
        endif()
    endif()
endforeach()
endif()
if(AZURE_ENABLE_SHADOW_HISTORY)
    get_property(_history_bases GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
    foreach(_history_base IN LISTS _history_bases)
        string(JSON _history_source GET "${_history_base}" source)
        string(JSON _history_output GET "${_history_base}" output)
        string(JSON _history_count LENGTH "${_history_base}" defines)
        set(_history_defines)
        if(_history_count GREATER 0)
            math(EXPR _history_last "${_history_count}-1")
            foreach(_history_index RANGE 0 ${_history_last})
                string(JSON _history_define GET "${_history_base}" defines ${_history_index})
                list(APPEND _history_defines "${_history_define}")
            endforeach()
        endif()
        set(_history_selected FALSE)
        if(_history_source STREQUAL "mesh.vert" AND NOT "AZURE_SNAPSHOT_DEPTH=1" IN_LIST _history_defines AND NOT "AZURE_OUTLINE_MASK=1" IN_LIST _history_defines)
            set(_history_selected TRUE)
        elseif(_history_source STREQUAL "mesh.frag" AND "AZURE_ORDINARY_EARLY_DEPTH=1" IN_LIST _history_defines AND NOT "AZURE_EXTENDED_MATERIAL_LIGHTING=1" IN_LIST _history_defines AND NOT "AZURE_INDEPENDENT_COVERAGE=1" IN_LIST _history_defines AND NOT "AZURE_GEOMETRY_SAMPLES=1" IN_LIST _history_defines AND NOT "AZURE_VIEW_FOG=1" IN_LIST _history_defines AND NOT "AZURE_STATIC_ISOLATION=1" IN_LIST _history_defines)
            set(_history_selected TRUE)
        endif()
        if("AZURE_OPAQUE_SNAPSHOT=1" IN_LIST _history_defines)
            set(_history_selected FALSE)
        endif()
        if(_history_selected)
            string(REGEX REPLACE "\\.spv$" "" _history_output "${_history_output}")
            string(REGEX REPLACE "\\.(vert|frag)$" "_shadow_history.\\1" _history_output "${_history_output}")
            compile_shader("${SHADER_SOURCE_DIR}/${_history_source}" DEFINES ${_history_defines} AZURE_SHADOW_HISTORY=1 OUTPUT_NAME "${_history_output}")
        endif()
    endforeach()
endif()
if(AZURE_COMPUTED_MATERIAL_VIEW_AVAILABLE)
    get_property(_viewquad_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
    set(_viewquad_program_count 0)
    set(_viewquad_pattern "^(mesh|character_snapshot)(_object)?_bindless(_clipmap)?(_field)?(_early)?(_lighting)?(_coverage)?\\.frag\\.spv$")
    set(_viewquad_expected_count 128)
    if(AZURE_COMPUTED_MATERIAL_VIEW_PROFILE STREQUAL "clipmap-probe-field-object-shadows")
        set(_viewquad_pattern "^(mesh|character_snapshot)_object_bindless_clipmap_field(_early)?(_lighting)?(_coverage)?\\.frag\\.spv$")
        set(_viewquad_expected_count 16)
    endif()
    foreach(_viewquad_base IN LISTS _viewquad_base_programs)
        string(JSON _viewquad_source GET "${_viewquad_base}" source)
        string(JSON _viewquad_output GET "${_viewquad_base}" output)
        if(NOT _viewquad_source STREQUAL "mesh.frag"
            OR NOT _viewquad_output MATCHES "${_viewquad_pattern}")
            continue()
        endif()
        set(_viewquad_defines AZURE_COMPUTED_MATERIAL_VIEW=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1)
        if(AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS)
            list(APPEND _viewquad_defines AZURE_REUSE_PROBE_DIFFUSE_TEXEL=1)
        endif()
        string(JSON _viewquad_define_count LENGTH "${_viewquad_base}" defines)
        if(_viewquad_define_count GREATER 0)
            math(EXPR _viewquad_last "${_viewquad_define_count}-1")
            foreach(_viewquad_i RANGE 0 ${_viewquad_last})
                string(JSON _viewquad_define GET "${_viewquad_base}" defines ${_viewquad_i})
                list(APPEND _viewquad_defines "${_viewquad_define}")
            endforeach()
        endif()
        string(REGEX REPLACE "\\.frag\\.spv$" "_viewquad.frag" _viewquad_output "${_viewquad_output}")
        compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_viewquad_defines} OUTPUT_NAME "${_viewquad_output}")
        math(EXPR _viewquad_program_count "${_viewquad_program_count}+1")
    endforeach()
    if(NOT _viewquad_program_count EQUAL _viewquad_expected_count)
        message(FATAL_ERROR "Computed material view requires exactly ${_viewquad_expected_count} canonical programs")
    endif()
endif()
# Explicit primary-UV policies share a bounded reference family. Typed lighting
# is always present in this opt-in family; existing default families retain
# their specialized code and program identities.
get_property(_uv_base_programs GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
foreach(_uv_base IN LISTS _uv_base_programs)
    string(JSON _uv_source GET "${_uv_base}" source)
    if(NOT _uv_source MATCHES "^(mesh|character_depth|shadow|outline_mask|outline_depth|outline)\\.frag$")
        continue()
    endif()
    set(_uv_defines AZURE_REFERENCE_MATERIAL_UV=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1)
    string(JSON _uv_count LENGTH "${_uv_base}" defines)
    if(_uv_count GREATER 0)
        math(EXPR _uv_last "${_uv_count}-1")
        foreach(_uv_i RANGE 0 ${_uv_last})
            string(JSON _uv_define GET "${_uv_base}" defines ${_uv_i})
            list(APPEND _uv_defines "${_uv_define}")
        endforeach()
    endif()
    if(_uv_source STREQUAL "mesh.frag")
        if("AZURE_HAIR_PIXEL_INTEGRAL=1" IN_LIST _uv_defines OR "AZURE_ORDINARY_EARLY_DEPTH=1" IN_LIST _uv_defines
            OR "AZURE_VIEW_FOG=1" IN_LIST _uv_defines OR "AZURE_EXTENDED_MATERIAL_LIGHTING=1" IN_LIST _uv_defines
            OR "AZURE_SURFACE_RADIANCE_REUSE=1" IN_LIST _uv_defines
            OR "AZURE_COMPUTED_MATERIAL_VIEW=1" IN_LIST _uv_defines)
            continue()
        endif()
        list(APPEND _uv_defines AZURE_EXTENDED_MATERIAL_LIGHTING=1)
    elseif(_uv_source STREQUAL "outline.frag" AND NOT "AZURE_VIEW_SCALED_OUTLINE=1" IN_LIST _uv_defines)
        continue()
    endif()
    string(JSON _uv_output GET "${_uv_base}" output)
    string(REGEX REPLACE "\\.frag\\.spv$" "_uvquad.frag" _uv_output "${_uv_output}")
    compile_shader("${SHADER_SOURCE_DIR}/${_uv_source}" DEFINES ${_uv_defines} OUTPUT_NAME "${_uv_output}")
endforeach()
# Same-frame storage uses the ordinary single-sample pipeline and computed SSR.
compile_shader("${SHADER_SOURCE_DIR}/opaque_radiance_test.comp")
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert" DEFINES AZURE_OBJECT_SHADOW=1 AZURE_COMPUTE_SKINNING=1
    AZURE_SURFACE_RADIANCE_REUSE=1 AZURE_OPAQUE_RADIANCE=1 OUTPUT_NAME opaque_radiance.vert)
set(_opaque_radiance_defines AZURE_ORDINARY_EARLY_DEPTH=1 AZURE_PROBE_FIELD=1 AZURE_IRRADIANCE_CLIPMAP=1
    AZURE_OBJECT_SHADOW=1 AZURE_BINDLESS=1 AZURE_OPAQUE_RADIANCE=1)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_opaque_radiance_defines} OUTPUT_NAME opaque_radiance.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_opaque_radiance_defines} AZURE_OPAQUE_SNAPSHOT=1 OUTPUT_NAME opaque_radiance_snapshot.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_opaque_radiance_defines}
    AZURE_EXTENDED_MATERIAL_LIGHTING=1 OUTPUT_NAME opaque_lit.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES ${_opaque_radiance_defines}
    AZURE_OPAQUE_SNAPSHOT=1 AZURE_EXTENDED_MATERIAL_LIGHTING=1 OUTPUT_NAME opaque_lit_snapshot.frag)
unset(_opaque_radiance_defines)
add_custom_target(AzureRenderShaders ALL DEPENDS ${COMPILED_SHADERS})
find_program(AZURE_DXC_EXECUTABLE NAMES dxc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
if(AZURE_DXC_EXECUTABLE)
    get_filename_component(AZURE_DXC_DIRECTORY "${AZURE_DXC_EXECUTABLE}" DIRECTORY)
    set(AZURE_DXC_DEPENDENCIES "${AZURE_DXC_EXECUTABLE}")
    foreach(AZURE_DXC_LIBRARY dxcompiler.dll libdxcompiler.so)
        if(EXISTS "${AZURE_DXC_DIRECTORY}/${AZURE_DXC_LIBRARY}")
            list(APPEND AZURE_DXC_DEPENDENCIES "${AZURE_DXC_DIRECTORY}/${AZURE_DXC_LIBRARY}")
        endif()
    endforeach()
    set(AZURE_PROJECTED_REFLECTION_SHADER "${SHADER_BINARY_DIR}/projected_reflection_trace.comp.spv")
    set(AZURE_PROJECTED_REFLECTION_DXC_ARGS -spirv -T cs_6_0 -E main -HV 2018 -fspv-target-env=vulkan1.1
        -fvk-b-shift 0 0 -fvk-t-shift 1 0 -fvk-s-shift 8 0 -fvk-u-shift 9 0 -Od)
    add_custom_command(OUTPUT "${AZURE_PROJECTED_REFLECTION_SHADER}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SHADER_BINARY_DIR}"
        COMMAND "${AZURE_DXC_EXECUTABLE}" ${AZURE_PROJECTED_REFLECTION_DXC_ARGS}
            -Fo "${AZURE_PROJECTED_REFLECTION_SHADER}" "${SHADER_SOURCE_DIR}/projected_reflection_trace.hlsl"
        DEPENDS "${SHADER_SOURCE_DIR}/projected_reflection_trace.hlsl" ${AZURE_DXC_DEPENDENCIES}
        COMMENT "Compiling projected reflection trace" VERBATIM)
    add_custom_target(AzureProjectedReflectionShaders DEPENDS "${AZURE_PROJECTED_REFLECTION_SHADER}")
    add_dependencies(AzureRenderShaders AzureProjectedReflectionShaders)
    set(_projected_dxc_json_args "")
    foreach(_argument IN LISTS AZURE_PROJECTED_REFLECTION_DXC_ARGS)
        list(APPEND _projected_dxc_json_args "\"${_argument}\"")
    endforeach()
    list(JOIN _projected_dxc_json_args "," _projected_dxc_json_arguments)
    set_property(GLOBAL APPEND PROPERTY AZURE_SHADER_DESCRIPTORS
        "{\"source\":\"projected_reflection_trace.hlsl\",\"output\":\"projected_reflection_trace.comp.spv\",\"defines\":[],\"compiler\":\"${AZURE_DXC_EXECUTABLE}\",\"arguments\":[${_projected_dxc_json_arguments}],\"outputOption\":\"-Fo\"}")
endif()
include(cmake/AzureShaderModules.cmake)
get_property(AZURE_SHADER_DESCRIPTORS GLOBAL PROPERTY AZURE_SHADER_DESCRIPTORS)
list(JOIN AZURE_SHADER_DESCRIPTORS ",\n" AZURE_SHADER_DESCRIPTORS_JSON)
list(LENGTH AZURE_SHADER_DESCRIPTORS AZURE_SHADER_PROGRAM_COUNT)
if(AZURE_SHADER_PROGRAM_COUNT GREATER 1024)
    message(FATAL_ERROR "Shader program catalog exceeds the bounded reload capacity")
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shader-reload.json" CONTENT
    "{\"schemaVersion\":2,\"maximumPrograms\":${AZURE_SHADER_PROGRAM_COUNT},\"sourceRoot\":\"${SHADER_SOURCE_DIR}\",\"binaryRoot\":\"${SHADER_BINARY_DIR}\",\"scratchRoot\":\"${CMAKE_CURRENT_BINARY_DIR}/developer/shaders\",\"compiler\":\"$<TARGET_FILE:Vulkan::glslc>\",\"programs\":[${AZURE_SHADER_DESCRIPTORS_JSON}]}\n")

# Engine targets expose explicit ownership and dependency boundaries.
add_library(AzureBuildOptions INTERFACE)
target_include_directories(AzureBuildOptions INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(AzureBuildOptions INTERFACE GLFW_INCLUDE_VULKAN
    AZURERENDER_VERSION="${PROJECT_VERSION}-rc1"
    $<$<CONFIG:Debug>:AZURERENDER_ENABLE_VALIDATION=1>)
if(MSVC)
    target_compile_options(AzureBuildOptions INTERFACE /W4 /WX /permissive- /wd4127 /wd4456 /wd4996)
else()
    target_compile_options(AzureBuildOptions INTERFACE -Wall -Wextra -Wpedantic -Werror -Wno-missing-field-initializers)
endif()
find_package(Threads REQUIRED)
add_library(AzureFoundation STATIC
    src/foundation/FileLock.cpp
    src/foundation/ImmutableBytes.cpp
    src/foundation/SettingRegistry.cpp
    src/diagnostics/RuntimeDiagnostics.cpp
    src/resources/ResourceLocator.cpp
)
add_library(AzurePlatform STATIC
    src/platform/NativeArguments.cpp
    src/platform/GlfwFrontend.cpp
    src/platform/ProcessRunner.cpp
    src/platform/PathSelection.cpp
    src/platform/PathCollection.cpp
)
add_library(AzureDevtools STATIC src/devtools/ShaderHotReloader.cpp src/devtools/ShaderCompileJob.cpp src/devtools/GeometryProcessCompiler.cpp)
target_link_libraries(AzureDevtools PUBLIC AzureRenderCore AzurePlatform AzureProcedural)
add_library(AzureProcedural STATIC src/assets/generators/ScadGenerator.cpp src/assets/generators/GeometryCompilerAdapter.cpp src/assets/generators/ProceduralGltfWriter.cpp src/assets/generators/RigTextGenerator.cpp)
target_link_libraries(AzureProcedural PUBLIC AzureRenderCore PRIVATE manifold::manifold)
add_executable(AzureGeometryCompiler tools/procedural/main.cpp)
add_executable(AzureMaterialValidator tools/MaterialValidator.cpp)
target_link_libraries(AzureMaterialValidator PRIVATE AzureRenderCore)
target_link_libraries(AzureGeometryCompiler PRIVATE AzureProcedural)
add_library(AzureAI STATIC src/ai/ModelClient.cpp src/ai/ModelProcess.cpp)
target_link_libraries(AzureAI PUBLIC AzureFoundation)
add_subdirectory(src/rhi)
add_subdirectory(src/render/graph)

include(src/render/RenderCoreSources.cmake)
target_sources(AzureRenderCore PRIVATE src/assets/geometry/EmbeddedGltfWriter.cpp)
target_sources(AzureRenderCore PRIVATE src/assets/GltfMaterials.cpp)
target_sources(AzureRenderCore PRIVATE src/assets/GltfGeometry.cpp)
target_sources(AzureRenderCore PRIVATE src/assets/GltfAnimation.cpp)
add_executable(AzureMetaGen tools/metagen/main.cpp)
set(AZURE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(AZURE_REFLECTION_OUTPUT "${AZURE_GENERATED_DIR}/reflection/GeneratedRegistry.hpp")
set(AZURE_COMPONENT_OUTPUT "${AZURE_GENERATED_DIR}/runtime/GeneratedComponents.hpp")
add_custom_command(OUTPUT "${AZURE_REFLECTION_OUTPUT}" "${AZURE_COMPONENT_OUTPUT}"
    COMMAND AzureMetaGen "${AZURE_REFLECTION_OUTPUT}" ecs/Components.hpp ecs/GameComponents.hpp ecs/CameraComponents.hpp ecs/ReferenceCameraComponents.hpp ecs/ObjectShadow.hpp --components-output "${AZURE_COMPONENT_OUTPUT}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/src"
    DEPENDS AzureMetaGen src/ecs/Components.hpp src/ecs/GameComponents.hpp src/ecs/CameraComponents.hpp src/ecs/ReferenceCameraComponents.hpp src/ecs/ObjectShadow.hpp
    VERBATIM)
add_library(AzureReflection STATIC src/reflection/Registry.cpp "${AZURE_REFLECTION_OUTPUT}")
target_include_directories(AzureReflection PUBLIC "${AZURE_GENERATED_DIR}")
target_link_libraries(AzureReflection PUBLIC AzureFoundation nlohmann_json::nlohmann_json)
add_library(AzureRuntime STATIC
    src/assets/scene/SceneExchange.cpp
    src/assets/scene/SceneExchange.hpp
    src/runtime/MaterialDocument.cpp
    src/runtime/ScriptRuntimeRegistry.cpp
    src/runtime/EngineSettings.cpp
    src/runtime/ObservationRegistry.cpp
    src/runtime/ModuleAssembly.cpp
    src/runtime/ComponentRegistry.cpp
    src/runtime/SystemRegistry.cpp
    "${AZURE_COMPONENT_OUTPUT}"
    src/app/CommandLine.cpp
    src/runtime/SceneDocument.cpp
    src/runtime/SceneRenderSnapshot.cpp
    src/runtime/RuntimeRenderSnapshotCache.cpp
    src/runtime/Project.cpp
    src/runtime/ProjectSaveStore.cpp
    src/runtime/MediaLibrary.cpp
    src/runtime/ProjectReferenceViews.cpp
    src/runtime/AssetDatabase.cpp
    src/runtime/AssetSourceCache.cpp
    src/runtime/AssetGeneration.cpp
    src/runtime/Level.cpp
    src/runtime/Prefab.cpp
    src/runtime/LevelSession.cpp
    src/runtime/PhysicsWorld.cpp
    src/runtime/physics/PhysicsShapeFactory.cpp
    src/runtime/camera/GameCameraService.cpp
    src/runtime/GameRuntime.cpp
    src/runtime/PreviousTransformSnapshot.cpp
    src/runtime/GameUi.cpp
    src/runtime/AnimationStateMachine.cpp
    src/animation/AnimationGraph.cpp
    src/animation/PoseInertializer.cpp
    src/animation/BlendSpace.cpp
    src/animation/PosePostProcessStack.cpp
    src/runtime/RuntimeFootPlant.cpp
    src/runtime/FootPlantConstraints.cpp
    src/runtime/FootPlantSwing.cpp
    src/runtime/PresentationAudio.cpp
    src/runtime/PresentationRuntime.cpp
    src/runtime/AudioRuntime.cpp
)
add_custom_target(AzureScriptBindingCheck
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/generate_script_bindings.py" --check
    VERBATIM)
add_library(AzureScriptingHost STATIC src/scripting/BindingDescriptor.cpp src/scripting/ScriptBindingHost.cpp src/scripting/ScriptHostSession.cpp)
target_link_libraries(AzureScriptingHost PUBLIC AzureRuntime)
add_dependencies(AzureScriptingHost AzureScriptBindingCheck)
option(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE "Enable trusted managed scripting prototypes" OFF)
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    if(NOT WIN32)
        message(FATAL_ERROR "Managed scripting prototype currently supports Windows x64")
    endif()
    find_program(AZURE_DOTNET_EXECUTABLE dotnet REQUIRED)
    file(GLOB_RECURSE AZURE_MANAGED_INPUTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.cs" "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.json" "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.csproj")
    set(AZURE_MANAGED_OUTPUT "${CMAKE_BINARY_DIR}/managed")
    add_custom_command(OUTPUT "${AZURE_MANAGED_OUTPUT}/complete.stamp"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_managed_scripts.py" --output "${AZURE_MANAGED_OUTPUT}"
        DEPENDS ${AZURE_MANAGED_INPUTS} schemas/script_bindings.json tools/build_managed_scripts.py
        VERBATIM)
    add_custom_target(AzureManagedArtifacts DEPENDS "${AZURE_MANAGED_OUTPUT}/complete.stamp")
    add_library(AzureManagedScripting STATIC src/scripting/dotnet/ManagedModule.cpp src/scripting/dotnet/ManagedScriptRuntime.cpp src/scripting/dotnet/ManagedScriptingModule.cpp)
    target_link_libraries(AzureManagedScripting PUBLIC AzureScriptingHost)
    add_dependencies(AzureManagedScripting AzureManagedArtifacts)
endif()
add_library(AzureLuaScripting STATIC src/scripting/lua/ScriptRuntime.cpp src/scripting/lua/LuaScriptingModule.cpp)
target_link_libraries(AzureLuaScripting PUBLIC AzureScriptingHost PRIVATE sol2::sol2 ${LUA_LIBRARIES})
target_include_directories(AzureLuaScripting PRIVATE ${LUA_INCLUDE_DIR})
add_library(AzureGameplay STATIC
    src/gameplay/CharacterMovementSystem.cpp
    src/gameplay/CameraFollowSystem.cpp
    src/gameplay/LocomotionSystem.cpp
    src/gameplay/SharedSystems.cpp)
target_link_libraries(AzureGameplay PUBLIC AzureRuntime)
add_library(AzureValidation STATIC src/validation/ValidationService.cpp src/validation/ValidationTransport.cpp)
target_link_libraries(AzureValidation PUBLIC AzureRuntime)
if(WIN32)
    target_link_libraries(AzureValidation PRIVATE ws2_32)
endif()
add_library(AzureProjectRuntime STATIC src/app/ProjectRuntimeAssembly.cpp)
target_link_libraries(AzureProjectRuntime PUBLIC AzureGameplay AzureLuaScripting)
if(AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE)
    target_link_libraries(AzureProjectRuntime PUBLIC AzureManagedScripting)
    target_compile_definitions(AzureProjectRuntime PRIVATE AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE=1)
else()
    target_compile_definitions(AzureProjectRuntime PRIVATE AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE=0)
endif()
add_library(AzureUi STATIC src/ui/localization/Localization.cpp src/ui/Widgets.cpp src/ui/Feedback.cpp src/ui/Containers.cpp src/ui/BrandMark.cpp src/ui/AppChrome.cpp)
target_link_libraries(AzureUi PUBLIC imgui::imgui)
target_include_directories(AzureUi PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_library(AzureEditor STATIC
    src/editor/scene/SceneImportService.cpp
    src/editor/documents/EditorDocumentManager.cpp
    src/editor/animation/AnimationPreviewService.cpp
    src/editor/scripts/ScriptAuthoringRegistry.cpp
    src/editor/scripts/ScriptAuthoringOperations.cpp
    src/editor/documents/EditorDocumentSession.cpp
    src/editor/documents/DocumentBatchTransaction.cpp
    src/editor/documents/DiagnosticOperations.cpp
    src/editor/preview/AssetThumbnailService.cpp
    src/editor/preview/DeveloperServices.cpp
    src/editor/ai/ProposalController.cpp
    src/editor/ai/ProposalOperations.cpp
    src/editor/ai/adapters/ProposalAdapters.cpp
    src/editor/panels/UiCatalogPanel.cpp
    src/editor/panels/SettingsPanel.cpp
    src/editor/panels/OutlinerPanel.cpp
    src/editor/panels/InspectorPanel.cpp
    src/editor/panels/ViewportPanel.cpp
    src/editor/panels/AssetBrowserPanel.cpp
    src/editor/panels/CapturePanel.cpp
    src/editor/panels/AnimationPanel.cpp
    src/editor/panels/GameplayDebugPanel.cpp
    src/editor/panels/BuildPanel.cpp
    src/editor/panels/ConsolePanel.cpp
    src/editor/SelectionService.cpp
    src/editor/properties/PropertyWidgets.cpp
    src/editor/console/ConsoleLogModel.cpp
    src/editor/commands/EditRegistry.cpp
    src/editor/commands/EditService.cpp
    src/editor/commands/EditTransaction.cpp
    src/editor/properties/PropertyEditorRegistry.cpp
    src/editor/properties/ReferencePickerService.cpp
    src/editor/commands/EditorOperations.cpp
    src/editor/viewport/SelectionBounds.cpp
    src/editor/viewport/EditorCameraService.cpp
    src/editor/viewport/GizmoController.cpp
    src/editor/documents/DocumentActionGuard.cpp
    src/editor/documents/EditorFeedback.cpp
    src/editor/documents/EditorTaskService.cpp
    src/editor/input/EditorInputRouter.cpp
    src/editor/input/ExternalFileDrop.cpp
    src/editor/EditorCameraController.cpp
    src/editor/EditorContext.cpp
    src/editor/EditorProjectEditing.cpp
    src/editor/EditorHierarchyEditing.cpp
    src/editor/content/ContentOperationService.cpp
    src/editor/content/PrefabAuthoringService.cpp
    src/editor/content/PrefabAuthoringOperations.cpp
    src/editor/panels/PrefabAuthoringPanel.cpp
    src/editor/material/MaterialEditingService.cpp
    src/editor/preview/ThumbnailProviderRegistry.cpp
    src/editor/panels/TextureAssetPanel.cpp
    src/editor/panels/AssetTransferPanel.cpp
    src/editor/panels/MaterialAssetPanel.cpp
    src/editor/panels/PhysicsAuthoringPanel.cpp
    src/editor/panels/DocumentTabs.cpp
    src/editor/panels/ScriptAuthoringPanel.cpp
    src/editor/panels/ProblemsPanel.cpp
    src/editor/panels/ContentAssistancePanel.cpp
    src/editor/viewport/ViewportOverlayRegistry.cpp
    src/editor/viewport/ViewportOverlays.cpp
    src/editor/viewport/PhysicsOverlays.cpp
    src/editor/content/AssetCatalog.cpp
    src/editor/content/ContentDirectoryModel.cpp
    src/editor/content/AssetEditorRegistry.cpp
    src/editor/content/AssetExportService.cpp
    src/editor/content/NodePresetRegistry.cpp
    src/editor/content/SceneNaming.cpp
    src/editor/content/ExternalDropImport.cpp
    src/editor/ui/ObjectCreationMenu.cpp
    src/editor/content/BuiltinGeometryService.cpp
    src/editor/AssetImportJob.cpp
    src/editor/EditorSession.cpp
    src/editor/GameBuildJob.cpp
    src/editor/EditorAutomation.cpp
    src/editor/EditorWorkspace.cpp
    src/editor/EditorWorkspaceUI.cpp
    src/editor/EditorTheme.cpp
    src/editor/shell/EditorChrome.cpp
    src/editor/EditorToolbar.cpp
    src/editor/ImGuiEditorLayer.cpp
)

target_link_libraries(AzureFoundation PUBLIC AzureBuildOptions nlohmann_json::nlohmann_json)
target_link_libraries(AzureFoundation PUBLIC Threads::Threads)
target_link_libraries(AzureFoundation PRIVATE zstd::libzstd)
target_compile_definitions(AzureFoundation PRIVATE AZURERENDER_DEVELOPMENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(AzurePlatform PUBLIC AzureFoundation Vulkan::Vulkan glfw)
if(WIN32)
    target_link_libraries(AzurePlatform PRIVATE ole32 shell32 uuid comctl32)
endif()
target_link_libraries(AzureRenderCore PUBLIC AzureGraph AzureRhi AzureFoundation Vulkan::Vulkan nlohmann_json::nlohmann_json RmlUi::RmlUi
    GPUOpen::VulkanMemoryAllocator OpenEXR::OpenEXR)
target_link_libraries(AzureRenderCore PRIVATE pugixml::pugixml Opus::opus OpusFile::opusfile mp3lame::mp3lame Microsoft::DirectXTex KTX::ktx assimp::assimp TIFF::TIFF WebP::webp ZLIB::ZLIB FLAC::FLAC Vorbis::vorbisenc)
add_subdirectory(src/assets/image/stb)
target_sources(AzureRenderCore PRIVATE $<TARGET_OBJECTS:AzureStbImageWriter>)
target_include_directories(AzureRenderCore PRIVATE "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")
if(AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION)
    target_compile_definitions(AzureRenderCore PRIVATE AZURE_DEFAULT_ISOLATION_VARIANTS=1)
endif()
target_link_libraries(AzureRuntime PUBLIC AzureRenderCore AzureReflection Jolt::Jolt RmlUi::RmlUi)
target_link_libraries(AzureRenderCore PRIVATE ozz::ozz_animation ozz::ozz_base)
target_link_libraries(AzureRuntime PRIVATE ozz::ozz_animation ozz::ozz_base)

add_executable(AzureOzzBake EXCLUDE_FROM_ALL tools/animation/AzureOzzBake.cpp)
target_link_libraries(AzureOzzBake PRIVATE AzureRenderCore ozz::ozz_animation_offline)
target_link_libraries(AzureRuntime PRIVATE zstd::libzstd)
target_include_directories(AzureRuntime SYSTEM PRIVATE ${MINIAUDIO_INCLUDE_DIR})
target_include_directories(AzureRenderCore SYSTEM PRIVATE ${MINIAUDIO_INCLUDE_DIR})
if(WIN32)
    target_link_libraries(AzureRuntime PRIVATE winmm ole32 uuid)
    target_link_libraries(AzureRenderCore PRIVATE winmm ole32 uuid)
endif()
target_sources(AzureEditor PRIVATE src/assets/geometry/SurfaceCoverage.cpp)
target_link_libraries(AzureEditor PUBLIC AzureUi AzureRuntime AzurePlatform AzureProjectRuntime AzureAI PRIVATE manifold::manifold)
if(TARGET imgui::imgui)
    target_sources(AzureEditor PRIVATE third_party/ImGuizmo/ImGuizmo.cpp src/editor/viewport/ViewportGizmo.cpp)
    set_source_files_properties(third_party/ImGuizmo/ImGuizmo.cpp PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/wd4245>")
    target_include_directories(AzureEditor PRIVATE third_party/ImGuizmo)
    target_include_directories(AzureEditor PRIVATE third_party/ImViewGuizmo)
    target_link_libraries(AzureEditor PUBLIC imgui::imgui)
    target_compile_definitions(AzureEditor PRIVATE AZURERENDER_HAS_IMGUI=1)
endif()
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
target_link_libraries(AzureRenderEngine PRIVATE AzureRuntime AzurePlatform AzureProjectRuntime AzureValidation)
target_include_directories(AzureRenderEngine PRIVATE "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")

add_library(AzureRenderHost STATIC $<TARGET_OBJECTS:AzureRenderEngine> src/app/EditorFrontend.cpp
    src/app/EditorFrontendRuntime.cpp src/app/EditorFrontendFrame.cpp src/app/EditorFrontendSession.cpp src/app/AzureRenderDevtools.cpp)
target_link_libraries(AzureRenderHost PUBLIC AzureRuntime AzurePlatform AzureEditor AzureValidation AzureDevtools)
if(TARGET imgui::imgui)
    target_compile_definitions(AzureRenderHost PRIVATE AZURERENDER_HAS_IMGUI=1)
endif()
add_library(AzurePlayerHost STATIC $<TARGET_OBJECTS:AzureRenderEngine> src/app/PlayerFrontend.cpp)
target_link_libraries(AzurePlayerHost PUBLIC AzureRuntime AzurePlatform AzureProjectRuntime AzureValidation)
foreach(AZURE_HOST_TARGET AzureRenderHost AzurePlayerHost)
    target_include_directories(${AZURE_HOST_TARGET} PRIVATE "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")
endforeach()
add_executable(AzureRender src/main.cpp)
target_link_libraries(AzureRender PRIVATE AzureRenderHost)
include(src/app/cmake/HostViewTargets.cmake)
include(src/extensions/RenderPipelineTargets.cmake)

add_executable(AzurePlayer src/player/main.cpp)
target_link_libraries(AzurePlayer PRIVATE AzurePlayerHost)
add_dependencies(AzureRender AzureRenderShaders)
add_dependencies(AzureRender AzureGeometryCompiler)
add_dependencies(AzurePlayer AzureRenderShaders)

add_executable(AzurePanelContactTool EXCLUDE_FROM_ALL tools/cloth/PanelTool.cpp)
target_include_directories(AzurePanelContactTool PRIVATE src)
target_compile_features(AzurePanelContactTool PRIVATE cxx_std_17)

if(BUILD_TESTING)
    include(tests/cmake/Rendering.cmake)
    include(tests/cmake/AssetsAndRuntime.cmake)
    include(tests/cmake/RuntimeAndTools.cmake)
    add_executable(AzureSpotShadowTests tests/local_shadows/SpotShadowTests.cpp)
    target_link_libraries(AzureSpotShadowTests PRIVATE AzureRenderCore)
    add_test(NAME AzureRender.SpotShadow COMMAND AzureSpotShadowTests)
    add_executable(AzurePanelContactTests tests/cloth/PanelContactTests.cpp)
    target_include_directories(AzurePanelContactTests PRIVATE src)
    target_compile_features(AzurePanelContactTests PRIVATE cxx_std_17)
    add_test(NAME AzureRender.PanelContact COMMAND AzurePanelContactTests)
    include(tests/cmake/GraphAndExtensions.cmake)
endif()

target_link_libraries(
    AzureRender
    PRIVATE
        Vulkan::Vulkan
        glfw
        nlohmann_json::nlohmann_json
        GPUOpen::VulkanMemoryAllocator
        OpenEXR::OpenEXR
)

# The VMA implementation unit is third-party code and does not satisfy the
# project warning gate; exempt only that file.
if(MSVC)
    set_source_files_properties(
        src/rhi/VulkanMemoryAllocatorImpl.cpp
        PROPERTIES COMPILE_OPTIONS "/W0")
else()
    set_source_files_properties(
        src/rhi/VulkanMemoryAllocatorImpl.cpp
        PROPERTIES COMPILE_OPTIONS "-w")
endif()


target_include_directories(
    AzureRender
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${TINYGLTF_INCLUDE_DIR}"
        "${STB_INCLUDE_DIR}"
)

target_compile_definitions(
    AzureRender
    PRIVATE
        GLFW_INCLUDE_VULKAN
        AZURERENDER_VERSION="${PROJECT_VERSION}-rc1"
        AZURERENDER_DEVELOPMENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
        $<$<CONFIG:Debug>:AZURERENDER_ENABLE_VALIDATION=1>
)

if(MSVC)
    # The strict warning gate is tuned for the GCC/MinGW baseline. MSVC reports
    # additional diagnostic classes that are not defects on this codebase:
    # C4456 (local shadowing of reused Vulkan *Info structs), C4996 (getenv),
    # and C4127 (conditions on compile-time constants such as kEnableValidation,
    # which is false in Release). They are demoted so the MSVC toolchain stays
    # buildable without weakening the GCC gate that CI enforces.
    target_compile_options(
        AzureRender
        PRIVATE
            /W4
            /WX
            /permissive-
            /wd4127
            /wd4456
            /wd4996
    )
else()
    target_compile_options(
        AzureRender
        PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Werror
            -Wno-missing-field-initializers
    )
endif()

if(WIN32)
    add_custom_command(
        TARGET AzureRender
        POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:glfw>"
                "$<TARGET_FILE_DIR:AzureRender>"
        COMMENT "Copying GLFW runtime"
    )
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
add_executable(AzureAssetExchange tools/asset-exchange/main.cpp)
target_link_libraries(AzureAssetExchange PRIVATE AzureRenderCore AzurePlatform)
install(TARGETS AzureRender AzurePlayer AzureMetaGen AzureGeometryCompiler AzureAssetExchange AzureMaterialValidator RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contracts/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/contracts")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/engine-evolution-manifest.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/write_engine_contracts.py"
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
install(
    DIRECTORY "${SHADER_BINARY_DIR}/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/shaders"
    FILES_MATCHING PATTERN "*.spv")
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
install(
    FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/LICENSE.txt"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses"
    RENAME "imgui-LICENSE.txt")
foreach(_pkg opus opusfile directxtex directxmath ktx zstd egl-registry opengl-registry libvorbis libogg libflac mp3lame tiff libwebp libjpeg-turbo liblzma libspng assimp jhasse-poly2tri kubazip minizip pugixml rapidjson utfcpp glfw3 tinygltf stb openexr imath libdeflate openjph nlohmann-json joltphysics ozz-animation lua sol2 rmlui miniaudio freetype libpng zlib bzip2 brotli manifold clipper2 tbb hwloc)
    if(EXISTS
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_pkg}/copyright")
        install(
            FILES
                "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_pkg}/copyright"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses"
            RENAME "${_pkg}-LICENSE.txt")
    endif()
endforeach()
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
    CONTENT "{\n  \"schemaVersion\": 1,\n  \"engineVersion\": \"${PROJECT_VERSION}\",\n  \"configuration\": \"$<CONFIG>\",\n  \"architecture\": \"${AZURERENDER_PACKAGE_ARCH}\",\n  \"platform\": \"${CMAKE_SYSTEM_NAME}\",\n  \"scriptBackends\": [${AZURE_SCRIPT_BACKENDS}]\n}\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/runtime-build-$<CONFIG>.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender" RENAME "runtime-build.json")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_game.py"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/ai_bridge.py"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tools/ai/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/tools/ai"
    FILES_MATCHING PATTERN "*.py" PATTERN "__pycache__" EXCLUDE)
set(CPACK_GENERATOR "ZIP;TGZ")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)


install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/fonts/NotoSansCJK-LICENSE.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/fonts/RmlUi-Sample-Fonts-LICENSE.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "LatoLatin-LICENSE.txt")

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

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/gknextengine/LICENSE.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "gkNextEngine-LICENSE.txt")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg/LICENSE.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "NanoSVG-LICENSE.txt")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg/SOURCE.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "NanoSVG-source.json")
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
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dotnet/LICENSE.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "dotnet-LICENSE.txt")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dotnet/THIRD-PARTY-NOTICES.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "dotnet-THIRD-PARTY-NOTICES.txt")
endif()


install(FILES third_party/ImGuizmo/LICENSE.txt DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "ImGuizmo-LICENSE.txt")
install(FILES third_party/ImGuizmo/source.json DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "ImGuizmo-source.json")
install(FILES third_party/ImViewGuizmo/LICENSE.txt DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "ImViewGuizmo-LICENSE.txt")
install(FILES third_party/ImViewGuizmo/source.json DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses" RENAME "ImViewGuizmo-source.json")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/physics-authoring.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")


install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/content-workflows.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/tutorials/editor-interaction.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/tutorials")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-08-content-workflows.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-09-character-rendering-repair.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-09-character-presentation-refinement.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

# Editor productization contracts.
if(BUILD_TESTING)
    add_executable(AzureEditorProjectFlowTests tests/EditorProjectFlowTests.cpp)
    target_link_libraries(AzureEditorProjectFlowTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.ProjectFlow COMMAND AzureEditorProjectFlowTests)
endif()

target_sources(AzureEditor PRIVATE src/editor/projects/ProjectOpenService.cpp)

target_sources(AzureEditor PRIVATE src/editor/panels/ProjectBrowserPanel.cpp src/editor/panels/EnvironmentPanel.cpp)

target_sources(AzureEditor PRIVATE src/editor/projects/ProjectCreateJob.cpp)

if(BUILD_TESTING AND Python3_Interpreter_FOUND)
    add_test(NAME AzureEditor.ProductizationGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_productization.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/productization")
    set_tests_properties(AzureEditor.ProductizationGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/project-workspace.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-09-editor-productization.md" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/hazel-fermion-manifest.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

if(BUILD_TESTING)
    add_executable(AzurePropertyEditingTests tests/PropertyEditingTests.cpp)
    target_link_libraries(AzurePropertyEditingTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.PropertyEditing COMMAND AzurePropertyEditingTests)
    add_executable(AzureReferencePickerTests tests/ReferencePickerTests.cpp)
    target_link_libraries(AzureReferencePickerTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.ReferencePicker COMMAND AzureReferencePickerTests)
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/property-editing.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
if(BUILD_TESTING AND TARGET AzureRender)
    add_test(NAME AzureEditor.PropertiesGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_editor_properties.py" --executable "$<TARGET_FILE:AzureRender>" --output "${CMAKE_CURRENT_BINARY_DIR}/property-ui-${CMAKE_BUILD_TYPE}")
    set_tests_properties(AzureEditor.PropertiesGpu PROPERTIES LABELS "gpu" RUN_SERIAL TRUE TIMEOUT 300)
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/content-transactions.md" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")

include(tests/cmake/ContentAndIntegration.cmake)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime"
    FILES_MATCHING PATTERN "*.md")

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-10-p5-closure-and-user-experience.md" "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/authoring-usability-manifest.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")
install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-11-pipeline-inspection.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/2026-10-11-asset-format-expansion.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/plans/asset-format-manifest.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/plans")

include(cmake/AzureAssetFormatTests.cmake)

install(FILES docs/runtime/image-format-import.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES docs/runtime/texture-containers.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES docs/licenses/texture-containers-source.json DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")
install(DIRECTORY docs/licenses/ktx DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")
install(FILES docs/licenses/image-codecs-source.json DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")
install(FILES docs/licenses/audio-codecs-source.json DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")
install(FILES docs/runtime/audio-format-import.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")
install(FILES docs/runtime/asset-exchange.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs/runtime")

if(BUILD_TESTING)
    add_executable(AzureAudioCodecTests tests/AudioCodecTests.cpp)
    add_executable(AzureCompressedAudioFormatsTests tests/CompressedAudioFormatsTests.cpp)
    target_link_libraries(AzureCompressedAudioFormatsTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.CompressedAudioGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_compressed_audio_workflows.py" --executable "$<TARGET_FILE:AzureRender>")
    set_tests_properties(AzureEditor.CompressedAudioGpu PROPERTIES LABELS "gpu" RUN_SERIAL TRUE TIMEOUT 420)
    add_test(NAME AzureAssets.CompressedAudioFormats COMMAND AzureCompressedAudioFormatsTests "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g23/evidence/2026-10-12/audio-fixtures" "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf")
    target_link_libraries(AzureAudioCodecTests PRIVATE AzureRuntime FLAC::FLAC Vorbis::vorbisenc mp3lame::mp3lame)
    add_test(NAME AzureAssets.AudioFormats COMMAND AzureAudioCodecTests "${CMAKE_CURRENT_BINARY_DIR}/audio-codec-fixtures")
    set_tests_properties(AzureAssets.AudioFormats PROPERTIES FIXTURES_SETUP AudioCodecFixtures)
    add_executable(AzureEditorAudioWorkflowTests tests/EditorAudioWorkflowTests.cpp)
    target_link_libraries(AzureEditorAudioWorkflowTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.AudioWorkflow COMMAND AzureEditorAudioWorkflowTests "${CMAKE_CURRENT_BINARY_DIR}/audio-codec-fixtures")
    set_tests_properties(AzureEditor.AudioWorkflow PROPERTIES FIXTURES_REQUIRED AudioCodecFixtures)
    add_executable(AzureAssetRoundTripTests tests/AssetRoundTripTests.cpp)
    add_executable(AzureFirstBatchAuthoringTests tests/FirstBatchAuthoringTests.cpp)
    target_link_libraries(AzureFirstBatchAuthoringTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.FirstBatchAuthoring COMMAND AzureFirstBatchAuthoringTests
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g19/evidence/2026-10-12/image-fixtures"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g20/evidence/2026-10-12/audio-fixtures"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g18/evidence/2026-10-12/converted-fixtures/fbx-target/animated.glb")
    add_executable(AzureEditorAssetTransferTests tests/EditorAssetTransferTests.cpp)
    target_link_libraries(AzureEditorAssetTransferTests PRIVATE AzureEditor)
    add_test(NAME AzureEditor.AssetTransfer COMMAND AzureEditorAssetTransferTests
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g19/evidence/2026-10-12/image-fixtures/alpha.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g20/evidence/2026-10-12/audio-fixtures/tone.wav")
    add_test(NAME AzureEditor.AssetTransferGpu COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_asset_transfer_workflows.py" --executable "$<TARGET_FILE:AzureRender>")
    set_tests_properties(AzureEditor.AssetTransferGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 420)
    foreach(_host AzureRender AzurePlayer)
        add_test(NAME "AzureEngine.UnicodeOutputs${_host}" COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_unicode_outputs.py" --executable "$<TARGET_FILE:${_host}>"
            --source "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g21/evidence/2026-10-12/roundtrip-outputs/glb-output/test_model.glb")
        set_tests_properties("AzureEngine.UnicodeOutputs${_host}" PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
    endforeach()
    add_test(NAME AzureTools.AssetExchange COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_asset_exchange.py" "$<TARGET_FILE:AzureAssetExchange>"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g19/evidence/2026-10-12/image-fixtures/alpha.png")
    target_link_libraries(AzureAssetRoundTripTests PRIVATE AzureRenderCore assimp::assimp)
    add_test(NAME AzureAssets.RoundTrip COMMAND AzureAssetRoundTripTests
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g19/evidence/2026-10-12/image-fixtures"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g20/evidence/2026-10-12/audio-fixtures"
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g18/evidence/2026-10-12/converted-fixtures/fbx-target/animated.glb")
endif()

if(WIN32)
    target_link_libraries(AzureRenderCore PRIVATE mfplat mfreadwrite mfuuid ole32 propsys)
endif()

install(FILES docs/licenses/compressed-audio-source.json DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")
install(DIRECTORY docs/licenses/compressed-audio DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/licenses")

# Installed editor startup uses the existing GLFW/Vulkan backend and project services.
if(WIN32 AND MSVC)
    target_link_options(AzureRender PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
endif()
target_sources(AzureEditor PRIVATE src/editor/projects/ProjectCenterController.cpp src/editor/projects/ProjectCenterView.cpp)
target_sources(AzureRenderHost PRIVATE src/app/ProjectCenterHost.cpp)

if(WIN32)
    add_executable(AzureGameLauncher WIN32 src/launcher/main.cpp)
    set_property(TARGET AzureGameLauncher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_libraries(AzureGameLauncher PRIVATE nlohmann_json::nlohmann_json shell32 ole32 uuid)
    install(TARGETS AzureGameLauncher RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(WIN32)
    file(TO_CMAKE_PATH "${Python3_EXECUTABLE}" AZURE_INSTALL_PYTHON_EXECUTABLE)
    install(CODE "execute_process(COMMAND \"${AZURE_INSTALL_PYTHON_EXECUTABLE}\" \"${CMAKE_CURRENT_SOURCE_DIR}/tools/install_python_runtime.py\" --destination \"\${CMAKE_INSTALL_PREFIX}/share/AzureRender/tools/python\" COMMAND_ERROR_IS_FATAL ANY)")
endif()

target_sources(AzurePlatform PRIVATE src/platform/WindowIcon.cpp)
install(DIRECTORY assets_public/brand DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/assets_public")

if(BUILD_TESTING)
    foreach(_ev_case IN ITEMS
        "ResourceManifest|test_resource_validation_manifest.py"
        "ResourceReader|test_resource_reader_probe.py"
        "ResourceValidationRunner|test_resource_validation_runner.py"
        "ValidationAssetExport|test_validation_asset_export.py"
        "SceneExchange|test_scene_exchange.py"
        "MaterialSemantics|test_material_semantics.py"
        "NativeRenderEvidence|test_native_render*.py"
        "NativeCharacter|test_native_character*.py"
        "NativeMeshUv|test_native_mesh_uv.py"
        "NativeVfxProfile|test_native_vfx_profile.py"
        "NativeColorSpace|test_native_color_space.py"
        "EndfieldNative|test_endfield_native*.py")
        string(REPLACE "|" ";" _ev_parts "${_ev_case}")
        list(GET _ev_parts 0 _ev_name)
        list(GET _ev_parts 1 _ev_file)
        add_test(NAME "AzureTools.${_ev_name}" COMMAND "${Python3_EXECUTABLE}"
            -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/tools" -p "${_ev_file}")
        set_tests_properties("AzureTools.${_ev_name}" PROPERTIES LABELS tools TIMEOUT 120)
    endforeach()
endif()

if(MSVC)
    get_property(AZURE_LOCAL_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(AZURE_LOCAL_TARGET IN LISTS AZURE_LOCAL_TARGETS)
        get_target_property(AZURE_LOCAL_TYPE ${AZURE_LOCAL_TARGET} TYPE)
        if(AZURE_LOCAL_TYPE STREQUAL "EXECUTABLE")
            target_sources(${AZURE_LOCAL_TARGET} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows-application.manifest")
        endif()
    endforeach()
endif()

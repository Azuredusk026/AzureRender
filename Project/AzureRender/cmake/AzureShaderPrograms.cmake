set(SHADER_PROBE_DIR "${SHADER_BINARY_DIR}/probes")

function(compile_shader source_file)
    get_filename_component(shader_name "${source_file}" NAME)
    set(oneValueArgs OUTPUT_NAME)
    set(multiValueArgs DEFINES)
    cmake_parse_arguments(SHADER "TEST_ONLY" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
    if(SHADER_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unsupported shader arguments: ${SHADER_UNPARSED_ARGUMENTS}")
    endif()
    if(SHADER_TEST_ONLY AND NOT BUILD_TESTING)
        return()
    endif()
    if(SHADER_OUTPUT_NAME)
        set(shader_name "${SHADER_OUTPUT_NAME}")
    endif()
    set(output_directory "${SHADER_BINARY_DIR}")
    if(SHADER_TEST_ONLY)
        set(output_directory "${SHADER_PROBE_DIR}")
    endif()
    set(shader_output "${output_directory}/${shader_name}.spv")
    set(shader_dependency_directory "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/shader-deps")
    set(shader_depfile "${shader_dependency_directory}/${shader_name}.d")
    set(shader_define_args)
    file(RELATIVE_PATH shader_source_name "${SHADER_SOURCE_DIR}" "${source_file}")
    if(shader_source_name MATCHES "^features/")
        list(APPEND shader_define_args "-I${SHADER_SOURCE_DIR}")
    endif()
    foreach(shader_define IN LISTS SHADER_DEFINES)
        list(APPEND shader_define_args "-D${shader_define}")
    endforeach()
    set(shader_target_environment "")
    if("AZURE_OPAQUE_RADIANCE=1" IN_LIST SHADER_DEFINES
       OR shader_name MATCHES "^(mesh|character_snapshot)(_object)?(_bindless)?(_clipmap)?(_field)?(_early(_shared)?_lighting|_coverage)[.]frag$")
        set(shader_target_environment "--target-env=vulkan1.1")
    elseif("AZURE_SURFACE_RADIANCE_REUSE=1" IN_LIST SHADER_DEFINES OR "AZURE_SURFACE_RADIANCE_CONSUMER=1" IN_LIST SHADER_DEFINES OR "AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1" IN_LIST SHADER_DEFINES)
        set(shader_target_environment "--target-env=vulkan1.3")
    elseif("AZURE_FRAGMENT_QUAD_OPERATIONS=1" IN_LIST SHADER_DEFINES)
        set(shader_target_environment "--target-env=vulkan1.1")
    endif()

    set(shader_arguments_json "")
    if(shader_target_environment)
        list(APPEND shader_define_args "${shader_target_environment}")
        set(shader_arguments_json "\"${shader_target_environment}\"")
    endif()

    add_custom_command(
        OUTPUT "${shader_output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${output_directory}" "${shader_dependency_directory}"
        COMMAND Vulkan::glslc ${shader_define_args} -MD -MF "${shader_depfile}" "${source_file}" -o "${shader_output}"
        COMMAND "${AZURE_SPIRV_VAL_EXECUTABLE}" --target-env vulkan1.3 --relax-block-layout "${shader_output}"
        DEPFILE "${shader_depfile}"
        DEPENDS Vulkan::glslc "${AZURE_SPIRV_VAL_EXECUTABLE}" "${source_file}"
        COMMENT "Compiling ${shader_name}"
        VERBATIM
    )

    if(SHADER_TEST_ONLY)
        set_property(DIRECTORY APPEND PROPERTY AZURE_TEST_SHADERS "${shader_output}")
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY AZURE_RUNTIME_SHADERS "${shader_output}")

    # Keep the compiler inputs in native CMake lists. JSON is an output only.
    if(shader_source_name MATCHES "^(mesh[.]vert|(mesh|character_depth|shadow|outline|outline_depth|outline_mask)[.]frag)$")
        set_property(DIRECTORY APPEND PROPERTY AZURE_MATERIAL_PROGRAMS "${shader_name}")
        set_property(DIRECTORY PROPERTY "AZURE_SOURCE_${shader_name}" "${shader_source_name}")
        set_property(DIRECTORY PROPERTY "AZURE_DEFINES_${shader_name}" "${SHADER_DEFINES}")
    endif()
    set(quoted_defines)
    foreach(define IN LISTS SHADER_DEFINES)
        list(APPEND quoted_defines "\"${define}\"")
    endforeach()
    list(JOIN quoted_defines "," shader_defines_json)
    set_property(DIRECTORY APPEND PROPERTY AZURE_SHADER_DESCRIPTORS
        "{\"source\":\"${shader_source_name}\",\"output\":\"${shader_name}.spv\",\"defines\":[${shader_defines_json}],\"arguments\":[${shader_arguments_json}]}")
    if((shader_source_name STREQUAL "mesh.vert" OR shader_source_name STREQUAL "outline.vert")
        AND NOT "AZURE_REFERENCE_CAMERA=1" IN_LIST SHADER_DEFINES AND NOT shader_name MATCHES "_radiance")
        string(REPLACE ".vert" "_reference_camera.vert" reference_shader_name "${shader_name}")
        compile_shader("${source_file}" DEFINES ${SHADER_DEFINES} AZURE_REFERENCE_CAMERA=1 OUTPUT_NAME "${reference_shader_name}")
    endif()
endfunction()

set(AZURE_SHADER_CATALOG_LIMIT 1024)
include("${CMAKE_CURRENT_LIST_DIR}/AzureSceneShaders.cmake")
azure_shared_lighting_programs()
get_property(test_shaders DIRECTORY PROPERTY AZURE_TEST_SHADERS)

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
    set(_projected_dxc_json_args "")
    foreach(_argument IN LISTS AZURE_PROJECTED_REFLECTION_DXC_ARGS)
        list(APPEND _projected_dxc_json_args "\"${_argument}\"")
    endforeach()
    list(JOIN _projected_dxc_json_args "," _projected_dxc_json_arguments)
    set_property(DIRECTORY APPEND PROPERTY AZURE_RUNTIME_SHADERS "${AZURE_PROJECTED_REFLECTION_SHADER}")
    set_property(DIRECTORY APPEND PROPERTY AZURE_SHADER_DESCRIPTORS
        "{\"source\":\"projected_reflection_trace.hlsl\",\"output\":\"projected_reflection_trace.comp.spv\",\"defines\":[],\"compiler\":\"${AZURE_DXC_EXECUTABLE}\",\"arguments\":[${_projected_dxc_json_arguments}],\"outputOption\":\"-Fo\"}")
endif()

get_property(AZURE_SHADER_DESCRIPTORS DIRECTORY PROPERTY AZURE_SHADER_DESCRIPTORS)
list(JOIN AZURE_SHADER_DESCRIPTORS ",\n" AZURE_SHADER_DESCRIPTORS_JSON)
list(LENGTH AZURE_SHADER_DESCRIPTORS AZURE_SHADER_PROGRAM_COUNT)
get_property(AZURE_RUNTIME_SHADERS DIRECTORY PROPERTY AZURE_RUNTIME_SHADERS)
add_custom_target(AzureRuntimeShaders DEPENDS ${AZURE_RUNTIME_SHADERS})
add_custom_target(AzureRenderShaders ALL DEPENDS ${test_shaders})
add_dependencies(AzureRenderShaders AzureRuntimeShaders)
list(LENGTH AZURE_RUNTIME_SHADERS output_count)
list(REMOVE_DUPLICATES AZURE_RUNTIME_SHADERS)
list(LENGTH AZURE_RUNTIME_SHADERS unique_count)
if(NOT unique_count EQUAL output_count OR NOT output_count EQUAL AZURE_SHADER_PROGRAM_COUNT)
    message(FATAL_ERROR "Each runtime shader must have one output and one reload descriptor")
endif()
message(STATUS "Runtime shader programs: ${AZURE_SHADER_PROGRAM_COUNT}/${AZURE_SHADER_CATALOG_LIMIT}")
if(AZURE_SHADER_PROGRAM_COUNT GREATER AZURE_SHADER_CATALOG_LIMIT)
    message(FATAL_ERROR "Shader program catalog exceeds the bounded reload capacity")
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shader-reload.json" CONTENT
    "{\"schemaVersion\":2,\"completeCatalog\":true,\"maximumPrograms\":${AZURE_SHADER_PROGRAM_COUNT},\"sourceRoot\":\"${SHADER_SOURCE_DIR}\",\"binaryRoot\":\"${SHADER_BINARY_DIR}\",\"scratchRoot\":\"${CMAKE_CURRENT_BINARY_DIR}/developer/shaders\",\"compiler\":\"$<TARGET_FILE:Vulkan::glslc>\",\"programs\":[${AZURE_SHADER_DESCRIPTORS_JSON}]}\n")

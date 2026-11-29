function(compile_shader source_file)
    get_filename_component(shader_name "${source_file}" NAME)
    set(oneValueArgs OUTPUT_NAME)
    set(multiValueArgs DEFINES)
    cmake_parse_arguments(SHADER "" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
    if(SHADER_OUTPUT_NAME)
        set(shader_name "${SHADER_OUTPUT_NAME}")
    endif()
    set(shader_output "${SHADER_BINARY_DIR}/${shader_name}.spv")
    set(shader_dependency_directory "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/shader-deps")
    set(shader_depfile "${shader_dependency_directory}/${shader_name}.d")
    set(shader_define_args)
    get_filename_component(shader_source_base "${source_file}" NAME)
    foreach(shader_define IN LISTS SHADER_DEFINES)
        list(APPEND shader_define_args "-D${shader_define}")
    endforeach()
    set(shader_target_environment "")
    if("AZURE_SURFACE_RADIANCE_REUSE=1" IN_LIST SHADER_DEFINES OR "AZURE_SURFACE_RADIANCE_CONSUMER=1" IN_LIST SHADER_DEFINES OR "AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1" IN_LIST SHADER_DEFINES)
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
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SHADER_BINARY_DIR}" "${shader_dependency_directory}"
        COMMAND Vulkan::glslc ${shader_define_args} -MD -MF "${shader_depfile}" "${source_file}" -o "${shader_output}"
        COMMAND "${AZURE_SPIRV_VAL_EXECUTABLE}" --target-env vulkan1.3 --relax-block-layout "${shader_output}"
        DEPFILE "${shader_depfile}"
        DEPENDS Vulkan::glslc "${AZURE_SPIRV_VAL_EXECUTABLE}" "${source_file}"
        COMMENT "Compiling ${shader_name}"
        VERBATIM
    )

    list(APPEND COMPILED_SHADERS "${shader_output}")
    set(COMPILED_SHADERS ${COMPILED_SHADERS} PARENT_SCOPE)
    set(shader_defines_json "")
    foreach(shader_define IN LISTS SHADER_DEFINES)
        if(shader_defines_json)
            string(APPEND shader_defines_json ",")
        endif()
        string(APPEND shader_defines_json "\"${shader_define}\"")
    endforeach()
    file(RELATIVE_PATH shader_source_name "${SHADER_SOURCE_DIR}" "${source_file}")
    if(shader_source_name MATCHES "^[.][.]/")
        get_filename_component(shader_source_name "${source_file}" NAME)
    endif()
    set_property(GLOBAL APPEND PROPERTY AZURE_SHADER_DESCRIPTORS
        "{\"source\":\"${shader_source_name}\",\"output\":\"${shader_name}.spv\",\"defines\":[${shader_defines_json}],\"arguments\":[${shader_arguments_json}]}")
    if((shader_source_base STREQUAL "mesh.vert" OR shader_source_base STREQUAL "outline.vert")
        AND NOT "AZURE_REFERENCE_CAMERA=1" IN_LIST SHADER_DEFINES AND NOT shader_name MATCHES "_radiance")
        string(REPLACE ".vert" "_reference_camera.vert" reference_shader_name "${shader_name}")
        compile_shader("${source_file}" DEFINES ${SHADER_DEFINES} AZURE_REFERENCE_CAMERA=1 OUTPUT_NAME "${reference_shader_name}")
        set(COMPILED_SHADERS ${COMPILED_SHADERS} PARENT_SCOPE)
    endif()
endfunction()

compile_shader("${SHADER_SOURCE_DIR}/features/atmosphere/atmosphere_luts.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/atmosphere/atmosphere_composite.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_fft.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_surface.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_surface.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_noise.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_weather.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_temporal.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_shadow.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_march.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_composite.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_receiver.frag")

if(BUILD_TESTING)
    compile_shader("${SHADER_SOURCE_DIR}/features/ocean/gerstner_probe.comp")
endif()

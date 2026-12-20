# A family only sees programs emitted before its declaration. The order here
# matches sceneFragmentVariant(): samples, clipmap, field, early, lighting, coverage.
function(azure_derive_fragments suffix)
    cmake_parse_arguments(RULE "" "PATTERN;EXPECT" "SOURCES;DEFINES;EXCLUDE;TRAILING" ${ARGN})
    if(RULE_UNPARSED_ARGUMENTS OR NOT RULE_SOURCES OR NOT RULE_DEFINES)
        message(FATAL_ERROR "Invalid shader family: ${suffix}")
    endif()

    get_property(programs DIRECTORY PROPERTY AZURE_MATERIAL_PROGRAMS)
    set(count 0)
    foreach(program IN LISTS programs)
        get_property(source DIRECTORY PROPERTY "AZURE_SOURCE_${program}")
        if(NOT source IN_LIST RULE_SOURCES OR (RULE_PATTERN AND NOT program MATCHES "${RULE_PATTERN}"))
            continue()
        endif()
        get_property(defines DIRECTORY PROPERTY "AZURE_DEFINES_${program}")
        set(skip FALSE)
        foreach(excluded IN LISTS RULE_EXCLUDE)
            if(excluded IN_LIST defines)
                set(skip TRUE)
                break()
            endif()
        endforeach()
        if(skip)
            continue()
        endif()

        string(REGEX REPLACE "[.]frag$" "_${suffix}.frag" output "${program}")
        compile_shader("${SHADER_SOURCE_DIR}/${source}" OUTPUT_NAME "${output}"
            DEFINES ${RULE_DEFINES} ${defines} ${RULE_TRAILING})
        math(EXPR count "${count}+1")
    endforeach()
    if(DEFINED RULE_EXPECT AND NOT count EQUAL RULE_EXPECT)
        message(FATAL_ERROR "Expected ${RULE_EXPECT} ${suffix} programs, got ${count}")
    endif()
endfunction()

set(coverage_sources character_depth.frag shadow.frag outline_depth.frag outline_mask.frag)
azure_derive_fragments(clipmap SOURCES mesh.frag DEFINES AZURE_IRRADIANCE_CLIPMAP=1)
azure_derive_fragments(field SOURCES mesh.frag DEFINES AZURE_PROBE_FIELD=1)
azure_derive_fragments(early SOURCES mesh.frag DEFINES AZURE_ORDINARY_EARLY_DEPTH=1
    EXCLUDE AZURE_GEOMETRY_SAMPLES=1 AZURE_HAIR_PIXEL_INTEGRAL=1)
azure_derive_fragments(lighting SOURCES mesh.frag DEFINES AZURE_EXTENDED_MATERIAL_LIGHTING=1)
azure_derive_fragments(coverage SOURCES mesh.frag ${coverage_sources} DEFINES AZURE_INDEPENDENT_COVERAGE=1)
# Only projected shells read the independent material coverage texture.
azure_derive_fragments(coverage SOURCES outline.frag DEFINES AZURE_INDEPENDENT_COVERAGE=1
    PATTERN "^outline_view_scaled" EXPECT 4)

if(AZURE_ENABLE_DEFAULT_ISOLATION_SPECIALIZATION)
    azure_derive_fragments(isolation0 SOURCES mesh.frag DEFINES AZURE_STATIC_ISOLATION=1
        PATTERN "^mesh.*_early(_lighting)?(_coverage)?[.]frag$")
endif()

# History and radiance share a single-sample early-depth path. Neither can
# replace the fallback lighting / coverage programs.
function(azure_history_programs)
    get_property(programs DIRECTORY PROPERTY AZURE_MATERIAL_PROGRAMS)
    foreach(program IN LISTS programs)
        get_property(source DIRECTORY PROPERTY "AZURE_SOURCE_${program}")
        get_property(defines DIRECTORY PROPERTY "AZURE_DEFINES_${program}")
        if(source STREQUAL "mesh.vert")
            if("AZURE_SNAPSHOT_DEPTH=1" IN_LIST defines OR "AZURE_OUTLINE_MASK=1" IN_LIST defines)
                continue()
            endif()
        elseif(source STREQUAL "mesh.frag")
            if(NOT "AZURE_ORDINARY_EARLY_DEPTH=1" IN_LIST defines
                OR "AZURE_EXTENDED_MATERIAL_LIGHTING=1" IN_LIST defines
                OR "AZURE_INDEPENDENT_COVERAGE=1" IN_LIST defines
                OR "AZURE_STATIC_ISOLATION=1" IN_LIST defines)
                continue()
            endif()
        else()
            continue()
        endif()
        set(path "${SHADER_SOURCE_DIR}/${source}")
        if(AZURE_ENABLE_SHADOW_HISTORY)
            if(NOT "AZURE_OPAQUE_SNAPSHOT=1" IN_LIST defines)
                string(REGEX REPLACE "[.](vert|frag)$" "_shadow_history.\\1" output "${program}")
                compile_shader("${path}" OUTPUT_NAME "${output}" DEFINES ${defines} AZURE_SHADOW_HISTORY=1)
            endif()
            continue()
        endif()

        # SceneMaterialSampling selects exactly one suffix per shader stage.
        set(suffix "_radiance")
        set(flags AZURE_SURFACE_RADIANCE_REUSE=1)
        if(source STREQUAL "mesh.frag")
            if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION AND NOT "AZURE_OPAQUE_SNAPSHOT=1" IN_LIST defines)
                string(APPEND suffix "_fast")
                list(APPEND flags AZURE_SURFACE_RADIANCE_FAST=1)
            endif()
            if(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS)
                string(APPEND suffix "_stats")
                list(APPEND flags AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1)
                if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION)
                    if("AZURE_OPAQUE_SNAPSHOT=1" IN_LIST defines)
                        list(PREPEND flags AZURE_SURFACE_RADIANCE_SPARSE_DIAGNOSTICS=1)
                    else()
                        list(APPEND flags AZURE_SURFACE_RADIANCE_SPARSE_DIAGNOSTICS=1
                            AZURE_SURFACE_RADIANCE_CAPTURE_FAILURES=1)
                    endif()
                endif()
            endif()
        endif()
        string(REGEX REPLACE "[.](vert|frag)$" "${suffix}.\\1" output "${program}")
        compile_shader("${path}" OUTPUT_NAME "${output}" DEFINES ${defines} ${flags})
    endforeach()
endfunction()

if(AZURE_ENABLE_SHADOW_HISTORY OR AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    azure_history_programs()
endif()

if(AZURE_COMPUTED_MATERIAL_VIEW_AVAILABLE)
    set(view_defines AZURE_COMPUTED_MATERIAL_VIEW=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1)
    if(AZURE_COMPUTED_MATERIAL_VIEW_BOUNDED_PROGRAMS)
        set(view_pattern "_object_bindless_clipmap_field")
        set(view_count 16)
        list(APPEND view_defines AZURE_REUSE_PROBE_DIFFUSE_TEXEL=1)
    else()
        set(view_pattern "(_object)?_bindless(_clipmap)?(_field)?")
        set(view_count 128)
    endif()
    azure_derive_fragments(viewquad SOURCES mesh.frag DEFINES ${view_defines} EXPECT ${view_count}
        PATTERN "^(mesh|character_snapshot)${view_pattern}(_early)?(_lighting)?(_coverage)?[.]frag$")
endif()

# UV gradients use the typed lighting implementation regardless of the
# original lighting policy. Keep source define order stable for recompilation.
set(uv_defines AZURE_REFERENCE_MATERIAL_UV=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1)
azure_derive_fragments(uvquad SOURCES mesh.frag DEFINES ${uv_defines}
    EXCLUDE AZURE_HAIR_PIXEL_INTEGRAL=1 AZURE_ORDINARY_EARLY_DEPTH=1 AZURE_EXTENDED_MATERIAL_LIGHTING=1
        AZURE_SURFACE_RADIANCE_REUSE=1 AZURE_COMPUTED_MATERIAL_VIEW=1
    TRAILING AZURE_EXTENDED_MATERIAL_LIGHTING=1)
azure_derive_fragments(uvquad SOURCES outline.frag ${coverage_sources} DEFINES ${uv_defines}
    PATTERN "^(character_|shadow|outline_(mask|depth|view_scaled))")

# Two and four samples use the same shader. Only opaque, non-snapshot early
# fragments receive this pair. Independent coverage retains per-sample color.
function(azure_shared_lighting_programs)
    # Leave one descriptor for the optional DXC tracing module. Large
    # experimental catalogs keep their existing sample-rate paths.
    get_property(existing DIRECTORY PROPERTY AZURE_SHADER_DESCRIPTORS)
    list(LENGTH existing count)
    math(EXPR proposed "${count} + 32 + 1")
    if(proposed GREATER AZURE_SHADER_CATALOG_LIMIT)
        set_property(SOURCE src/render/scene_passes/SceneMaterialSampling.cpp src/app/AzureRenderApp.cpp
            APPEND PROPERTY COMPILE_DEFINITIONS AZURE_EXCLUDE_SHARED_MSAA_LIGHTING=1)
        message(STATUS "MSAA shared lighting omitted to retain the selected shader profile")
        return()
    endif()
    azure_derive_fragments(shared SOURCES mesh.frag DEFINES AZURE_MSAA_SHARED_LIGHTING=1 EXPECT 16
        PATTERN "^mesh(_object)?(_bindless)?(_clipmap)?(_field)?_early[.]frag$")
    azure_derive_fragments(lighting SOURCES mesh.frag DEFINES AZURE_EXTENDED_MATERIAL_LIGHTING=1 EXPECT 16
        PATTERN "^mesh(_object)?(_bindless)?(_clipmap)?(_field)?_early_shared[.]frag$")
endfunction()

compile_shader("${SHADER_SOURCE_DIR}/features/fullscreen_triangle.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/strands/strand_guide.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/strands/strand_ribbon.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/strands/strand_ribbon.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/strands/strand_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/layered_2d.vert")
compile_shader("${SHADER_SOURCE_DIR}/layered_2d.frag")
compile_shader("${SHADER_SOURCE_DIR}/layered_weather.frag")
compile_shader("${SHADER_SOURCE_DIR}/layered_transition.frag")
compile_shader("${SHADER_SOURCE_DIR}/layered_particles.comp")
compile_shader("${SHADER_SOURCE_DIR}/layered_particles.vert")
compile_shader("${SHADER_SOURCE_DIR}/layered_particles.frag")
compile_shader("${SHADER_SOURCE_DIR}/screen_lens.frag")
compile_shader("${SHADER_SOURCE_DIR}/npr_light.frag")
compile_shader("${SHADER_SOURCE_DIR}/npr_light.frag" DEFINES AZURE_INPUT_ATTACHMENT=1 OUTPUT_NAME npr_subpass.frag)
compile_shader("${SHADER_SOURCE_DIR}/npr_light.frag" DEFINES AZURE_INPUT_ATTACHMENT=1 AZURE_LOCAL_DYNAMIC=1 OUTPUT_NAME npr_dynamic.frag)
compile_shader("${SHADER_SOURCE_DIR}/features/atmosphere/atmosphere_luts.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/atmosphere/atmosphere_composite.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_evolve.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_surface.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_surface.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_spray.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_spray.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_drift.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/granular/granular_drift.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_fft.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_shore.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_depth.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_lens_side.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_normal_mip.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_surface.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_surface.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_surface.vert" DEFINES AZURE_OCEAN_INTERFACE=1 OUTPUT_NAME ocean_interface.vert)
compile_shader("${SHADER_SOURCE_DIR}/features/ocean/ocean_surface.frag" DEFINES AZURE_OCEAN_INTERFACE=1 OUTPUT_NAME ocean_interface.frag)
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_path.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_scatter.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_flux.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_glow.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_snow.vert")
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_snow.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/water/water_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_noise.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_weather.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_temporal.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_shadow.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_march.comp")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_composite.frag")
compile_shader("${SHADER_SOURCE_DIR}/features/volumetric_clouds/cloud_receiver.frag")

compile_shader("${SHADER_SOURCE_DIR}/editor_ui.frag")
if(AZURE_ENABLE_SURFACE_RADIANCE_REUSE)
    if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_validation.frag")
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_selection_commit.comp" TEST_ONLY)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_selection_commit.comp" DEFINES AZURE_SURFACE_RADIANCE_DRAW_SELECTION=1 OUTPUT_NAME surface_radiance_draw_commit.comp)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 AZURE_SURFACE_RADIANCE_FAST_PROBE=1 OUTPUT_NAME surface_radiance_fast_probe.frag TEST_ONLY)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_depth_copy.vert")
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_depth_copy.frag")
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_depth_copy.frag" DEFINES AZURE_SURFACE_RADIANCE_PROBE=1 OUTPUT_NAME surface_radiance_depth_copy_probe.frag TEST_ONLY)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_validation.frag" DEFINES AZURE_SURFACE_RADIANCE_PROBE=1 OUTPUT_NAME surface_radiance_validation_probe.frag TEST_ONLY)
    endif()
    compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.vert" TEST_ONLY)
    compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" TEST_ONLY)
    compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 OUTPUT_NAME surface_radiance_consumer.frag TEST_ONLY)
    if(AZURE_ENABLE_SURFACE_RADIANCE_DIAGNOSTICS)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 OUTPUT_NAME surface_radiance_probe_stats.frag TEST_ONLY)
        compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 OUTPUT_NAME surface_radiance_consumer_stats.frag TEST_ONLY)
        if(AZURE_ENABLE_SURFACE_RADIANCE_FRAME_SELECTION)
            compile_shader("${SHADER_SOURCE_DIR}/surface_radiance_probe.frag" DEFINES AZURE_SURFACE_RADIANCE_CONSUMER=1 AZURE_SURFACE_RADIANCE_FAST_PROBE=1 AZURE_SURFACE_RADIANCE_DIAGNOSTICS=1 AZURE_SURFACE_RADIANCE_SPARSE_DIAGNOSTICS=1 AZURE_SURFACE_RADIANCE_CAPTURE_FAILURES=1 OUTPUT_NAME surface_radiance_capture_probe.frag TEST_ONLY)
        endif()
    endif()
endif()
compile_shader("${SHADER_SOURCE_DIR}/editor_ui.frag" DEFINES AZURE_EDITOR_SRGB=1 OUTPUT_NAME editor_ui_srgb.frag)

# Geometry and reference depth
compile_shader("${SHADER_SOURCE_DIR}/mesh.vert")
compile_shader("${SHADER_SOURCE_DIR}/planar_scene.vert")
compile_shader("${SHADER_SOURCE_DIR}/planar_scene.frag")
compile_shader("${SHADER_SOURCE_DIR}/planar_scene.frag" DEFINES AZURE_BINDLESS=1 OUTPUT_NAME planar_scene_bindless.frag)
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

# Visibility and deformation
compile_shader("${SHADER_SOURCE_DIR}/shadow_history_clear.comp")
compile_shader("${SHADER_SOURCE_DIR}/screen_object_visibility.vert")
compile_shader("${SHADER_SOURCE_DIR}/screen_object_visibility.frag")
compile_shader("${SHADER_SOURCE_DIR}/shadow_bounds.comp")
if(AZURE_ENABLE_BATCHED_SHADOW_BOUNDS)
compile_shader("${SHADER_SOURCE_DIR}/shadow_bounds.comp" DEFINES AZURE_SHADOW_BOUNDS_BATCH=1 OUTPUT_NAME shadow_bounds_batch.comp)
endif()
compile_shader("${SHADER_SOURCE_DIR}/stable_key_sort.comp")
compile_shader("${SHADER_SOURCE_DIR}/conservative_occlusion.comp")
compile_shader("${SHADER_SOURCE_DIR}/predicate_draw_selection.comp")
compile_shader("${SHADER_SOURCE_DIR}/transparent_deform.comp")
compile_shader("${SHADER_SOURCE_DIR}/transparent_depth_keys.comp")
compile_shader("${SHADER_SOURCE_DIR}/transparent_index_scatter.comp")
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert" OUTPUT_NAME reference_depth_frame.vert DEFINES AZURE_REFERENCE_DEPTH_POSITION_FRAME=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert" OUTPUT_NAME reference_depth_masked_frame.vert DEFINES AZURE_REFERENCE_DEPTH_POSITION_FRAME=1 AZURE_REFERENCE_DEPTH_MASKED=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert")
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.frag")
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.vert" OUTPUT_NAME reference_depth_masked.vert DEFINES AZURE_REFERENCE_DEPTH_MASKED=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.frag" OUTPUT_NAME reference_depth_masked.frag DEFINES AZURE_REFERENCE_DEPTH_MASKED=1)
compile_shader("${SHADER_SOURCE_DIR}/reference_depth.frag" OUTPUT_NAME reference_depth_ellipse.frag DEFINES AZURE_REFERENCE_DEPTH_MASKED=1 AZURE_REFERENCE_DEPTH_ELLIPSE=1 AZURE_FRAGMENT_QUAD_OPERATIONS=1)
compile_shader("${SHADER_SOURCE_DIR}/motion_vector.vert")
compile_shader("${SHADER_SOURCE_DIR}/motion_outline.vert")
compile_shader("${SHADER_SOURCE_DIR}/motion_vector.frag")
compile_shader("${SHADER_SOURCE_DIR}/temporal_copy.frag")
compile_shader("${SHADER_SOURCE_DIR}/temporal_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/temporal_resolve.frag" DEFINES AZURE_TEMPORAL_DISPLAY_MASK=1 OUTPUT_NAME temporal_display_resolve.frag)

# Reflections
compile_shader("${SHADER_SOURCE_DIR}/reflection_spatial_filter.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_signal_pyramid.comp" DEFINES AZURE_REFLECTION_PACKED=1 OUTPUT_NAME reflection_signal_pyramid_packed.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_signal_pyramid.comp" OUTPUT_NAME reflection_signal_pyramid_float.comp)
compile_shader("${SHADER_SOURCE_DIR}/depth_pyramid.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_reprojection.comp")
compile_shader("${SHADER_SOURCE_DIR}/projected_reflection_prepare.comp")
compile_shader("${SHADER_SOURCE_DIR}/reflection_trace.comp" DEFINES AZURE_REFLECTION_PACKED=1 OUTPUT_NAME reflection_trace_packed.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_trace.comp" OUTPUT_NAME reflection_trace_float.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_temporal.comp" DEFINES AZURE_REFLECTION_PACKED=1 OUTPUT_NAME reflection_temporal_packed.comp)
compile_shader("${SHADER_SOURCE_DIR}/reflection_temporal.comp" OUTPUT_NAME reflection_temporal_float.comp)

# Surface, snapshot and outline variants
compile_shader("${SHADER_SOURCE_DIR}/character_depth.frag" DEFINES AZURE_BINDLESS=1 OUTPUT_NAME character_depth_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OPAQUE_SNAPSHOT=1 OUTPUT_NAME character_snapshot.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_OPAQUE_SNAPSHOT=1 AZURE_BINDLESS=1 OUTPUT_NAME character_snapshot_bindless.frag)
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
compile_shader("${SHADER_SOURCE_DIR}/outline_mask.frag")
compile_shader("${SHADER_SOURCE_DIR}/scene_multisample_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/scene_multisample_resolve.frag" DEFINES AZURE_DISPLAY_MASK=1 OUTPUT_NAME scene_multisample_display_resolve.frag)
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

# Composition, UI and standalone scenes
compile_shader("${SHADER_SOURCE_DIR}/monochrome_screen_noise.frag")
compile_shader("${SHADER_SOURCE_DIR}/opening_blackout.frag")
compile_shader("${SHADER_SOURCE_DIR}/signal_noise.frag")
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
if(NOT AZURE_OMIT_BLACKHOLE_EXAMPLE)
    compile_shader("${SHADER_SOURCE_DIR}/blackhole.frag")
endif()
compile_shader("${SHADER_SOURCE_DIR}/pathtracing.comp")
compile_shader("${SHADER_SOURCE_DIR}/pathtracing.frag")
compile_shader("${SHADER_SOURCE_DIR}/sky.frag")
compile_shader("${SHADER_SOURCE_DIR}/sky_material.frag")
compile_shader("${SHADER_SOURCE_DIR}/sky_material.frag" DEFINES AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME sky_material_samples.frag)
if(NOT AZURE_OMIT_BLACKHOLE_EXAMPLE)
    compile_shader("${SHADER_SOURCE_DIR}/blackhole_taa.frag")
    compile_shader(
        "${SHADER_SOURCE_DIR}/blackhole_taa.frag"
        DEFINES AZURE_COMPUTE_BLOOM=1
        OUTPUT_NAME blackhole_taa_compute.frag)
    compile_shader("${SHADER_SOURCE_DIR}/blackhole_composite.frag")
endif()
compile_shader("${SHADER_SOURCE_DIR}/scene_linear.frag")
compile_shader("${SHADER_SOURCE_DIR}/view_resolve.frag")
compile_shader("${SHADER_SOURCE_DIR}/spatial_antialiasing.frag")
compile_shader("${SHADER_SOURCE_DIR}/fsr1_easu.frag")
compile_shader("${SHADER_SOURCE_DIR}/fsr1_rcas.frag")
compile_shader("${SHADER_SOURCE_DIR}/bloom_downsample.comp")
compile_shader("${SHADER_SOURCE_DIR}/bloom_progressive.comp")
compile_shader("${SHADER_SOURCE_DIR}/bloom_composite.comp")
compile_shader("${SHADER_SOURCE_DIR}/ibl_prefilter.comp")
compile_shader("${SHADER_SOURCE_DIR}/skin.comp")

include("${CMAKE_CURRENT_LIST_DIR}/AzureMaterialVariants.cmake")

# Standalone passes use only the binding and sample modes declared here.
# They never go through the scene material policy expansion.
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_PROJECTED_HISTORY_LAYER=1 OUTPUT_NAME character_projected_history.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_PROJECTED_HISTORY_LAYER=1 AZURE_BINDLESS=1 OUTPUT_NAME character_projected_history_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 OUTPUT_NAME mesh_fog.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 AZURE_BINDLESS=1 OUTPUT_NAME mesh_fog_bindless.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME mesh_fog_samples.frag)
compile_shader("${SHADER_SOURCE_DIR}/mesh.frag" DEFINES AZURE_VIEW_FOG=1 AZURE_BINDLESS=1 AZURE_GEOMETRY_SAMPLES=1 OUTPUT_NAME mesh_fog_bindless_samples.frag)

# Same-frame storage uses the ordinary single-sample pipeline and computed SSR.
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

# Test fixtures still share the build output directory used by GPU tests.
foreach(probe IN ITEMS
    beauty_composition_test.comp
    bloom_pyramid_test.comp
    color_grading_lut_test.comp
    scene_grade_test.comp
    depth_bias_test.frag
    depth_prepass_test.frag
    depth_prepass_test.vert
    features/ocean/gerstner_probe.comp
    features/water/water_transport_probe.comp
    irradiance_clipmap_test.comp
    irradiance_grid_test.comp
    irradiance_query_test.comp
    material_output_precision_test.comp
    material_uv_gradients_test.vert
    motion_pose_test.comp
    motion_projection_test.comp
    multisample_probe.frag
    multisample_probe.vert
    object_shadow_filter_test.comp
    octahedral_environment_test.comp
    opaque_radiance_test.comp
    readonly_depth_test.frag
    readonly_depth_test.vert
    reference_clip_projection_test.comp
    reference_position_frame_test.comp
    reference_raster_projection_test.comp
    reflection_probe_field_test.comp
    reflection_surface_test.comp
    sampled_texture_channels_test.comp
    sampled_upload_test.comp
    scene_instance_layout_test.comp
    scene_multisample_probe.frag
    shadow_filter_test.comp
    shadow_history_ownership_test.frag
    shadow_history_ownership_test.vert
    specialization_test.comp
    specialization_test.frag
    specialization_test.vert
    specular_ramp_test.comp
    surface_response_test.comp)
    compile_shader("${SHADER_SOURCE_DIR}/${probe}" TEST_ONLY)
endforeach()
compile_shader("${SHADER_SOURCE_DIR}/material_uv_gradients_test.frag" DEFINES AZURE_FRAGMENT_QUAD_OPERATIONS=1 TEST_ONLY)

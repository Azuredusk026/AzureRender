add_subdirectory(examples/render-only)
include(tests/cmake/RenderEssentials.cmake)
add_test(NAME AzureEngine.SourceReview COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_package_source_review.py")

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

add_executable(AzureEditorPluginTests tests/EditorPluginTests.cpp)
target_link_libraries(AzureEditorPluginTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.Plugins COMMAND AzureEditorPluginTests)

add_executable(AzureEditorPackageIntegrationTests EXCLUDE_FROM_ALL tests/plugins/EditorPackageIntegrationTests.cpp)
target_link_libraries(AzureEditorPackageIntegrationTests PRIVATE AzureUiEditor AzureAnimatorGraphEditor
    AzureAudioMixerEditor AzureNarrativeEditor AzureVfxEditor)
add_test(NAME AzureEditor.PackageIntegration COMMAND AzureEditorPackageIntegrationTests)

# Editor productization contracts.

add_executable(AzureEditorProjectFlowTests tests/EditorProjectFlowTests.cpp)
target_link_libraries(AzureEditorProjectFlowTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.ProjectFlow COMMAND AzureEditorProjectFlowTests)

if(Python3_Interpreter_FOUND)
    add_test(NAME AzureEditor.ProductizationGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_editor_productization.py" --executable $<TARGET_FILE:AzureRender> --output "${CMAKE_CURRENT_BINARY_DIR}/productization")
    set_tests_properties(AzureEditor.ProductizationGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 600)
endif()

add_executable(AzurePropertyEditingTests tests/PropertyEditingTests.cpp)
target_link_libraries(AzurePropertyEditingTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.PropertyEditing COMMAND AzurePropertyEditingTests)
add_executable(AzureReferencePickerTests tests/ReferencePickerTests.cpp)
target_link_libraries(AzureReferencePickerTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.ReferencePicker COMMAND AzureReferencePickerTests)

if(TARGET AzureRender)
    add_test(NAME AzureEditor.PropertiesGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_editor_properties.py" --executable "$<TARGET_FILE:AzureRender>" --output "${CMAKE_CURRENT_BINARY_DIR}/property-ui-${CMAKE_BUILD_TYPE}")
    set_tests_properties(AzureEditor.PropertiesGpu PROPERTIES LABELS "gpu" RUN_SERIAL TRUE TIMEOUT 300)
endif()

include(tests/cmake/ContentAndIntegration.cmake)
include(cmake/AzureAssetFormatTests.cmake)

add_executable(AzureAudioCodecTests tests/AudioCodecTests.cpp)
add_executable(AzureCompressedAudioFormatsTests tests/CompressedAudioFormatsTests.cpp)
target_link_libraries(AzureCompressedAudioFormatsTests PRIVATE AzureEditor)
add_test(NAME AzureEditor.CompressedAudioGpu COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_compressed_audio_workflows.py" --executable "$<TARGET_FILE:AzureRender>")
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
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_asset_transfer_workflows.py" --executable "$<TARGET_FILE:AzureRender>")
set_tests_properties(AzureEditor.AssetTransferGpu PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 420)
foreach(_host AzureRender AzurePlayer)
    add_test(NAME "AzureEngine.UnicodeOutputs${_host}" COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_unicode_outputs.py" --executable "$<TARGET_FILE:${_host}>"
        --source "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g21/evidence/2026-10-12/roundtrip-outputs/glb-output/test_model.glb")
    set_tests_properties("AzureEngine.UnicodeOutputs${_host}" PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 120)
endforeach()
add_test(NAME AzureTools.AssetExchange COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_asset_exchange.py" "$<TARGET_FILE:AzureAssetExchange>"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g19/evidence/2026-10-12/image-fixtures/alpha.png")
target_link_libraries(AzureAssetRoundTripTests PRIVATE AzureAssetFormats assimp::assimp)
add_test(NAME AzureAssets.RoundTrip COMMAND AzureAssetRoundTripTests
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_public/test_model.gltf"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g19/evidence/2026-10-12/image-fixtures"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g20/evidence/2026-10-12/audio-fixtures"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/acceptance/g18/evidence/2026-10-12/converted-fixtures/fbx-target/animated.glb")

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
        -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/tests/python" -p "${_ev_file}")
    set_tests_properties("AzureTools.${_ev_name}" PROPERTIES LABELS tools TIMEOUT 120)
endforeach()

# Tests that exercise both the host and a project-selected editor extension.
foreach(target IN ITEMS AzureStoryDocumentTests AzureStoryAuthoringTests
                        AzureWorkbenchPresetServiceTests AzureEditorProjectFlowTests)
    target_link_libraries(${target} PRIVATE AzureNarrativeEditor)
endforeach()

include(tests/cmake/GameplayContracts.cmake)
add_test(NAME AzureTools.Archive COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_tool_archive.py")
set_tests_properties(AzureTools.Archive PROPERTIES LABELS tools TIMEOUT 60)
add_test(NAME AzureTools.Fixtures COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_tool_fixtures.py")
set_tests_properties(AzureTools.Fixtures PROPERTIES LABELS tools TIMEOUT 60)
add_test(NAME AzureTools.PythonLayout COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_python_layout.py")
set_tests_properties(AzureTools.PythonLayout PROPERTIES LABELS tools TIMEOUT 60)
add_test(NAME AzureTools.Commands COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_tool_commands.py")
set_tests_properties(AzureTools.Commands PROPERTIES LABELS tools TIMEOUT 60)
add_test(NAME AzureTools.MaterialViewCoverage COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_material_view_coverage.py")
set_tests_properties(AzureTools.MaterialViewCoverage PROPERTIES LABELS tools TIMEOUT 60
    ENVIRONMENT "Vulkan_GLSLC_EXECUTABLE=$<TARGET_FILE:Vulkan::glslc>")
if(WIN32)
    add_test(NAME AzureTools.WindowsRuntimeCheck COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/python/test_windows_runtime_check.py")
    set_tests_properties(AzureTools.WindowsRuntimeCheck PROPERTIES LABELS tools TIMEOUT 90)
endif()
include(tests/cmake/Narrative.cmake)

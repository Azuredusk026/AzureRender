# Decoders own their input and output buffers. Format adapters and export jobs
# live above the decoders, so rendering never links audio or model exporters.
add_subdirectory(src/assets/image/stb)
add_library(AzureImageCodec STATIC
    src/assets/image/stb/StbImageReader.cpp
    $<TARGET_OBJECTS:AzureStbImageWriter>
    src/assets/image/ImageCodec.cpp
    src/assets/image/SvgCodec.cpp
    src/assets/image/TextureContainerAdapter.cpp
)
target_include_directories(AzureImageCodec PRIVATE "${STB_INCLUDE_DIR}")
target_link_libraries(AzureImageCodec
    PUBLIC AzureFoundation
    PRIVATE Vulkan::Headers pugixml::pugixml Microsoft::DirectXTex KTX::ktx
        OpenEXR::OpenEXR TIFF::TIFF WebP::webp)

add_library(AzureAudioCodec STATIC
    src/assets/audio/AudioCodec.cpp
    src/assets/audio/CompressedAudioAdapter.cpp
    src/assets/audio/MiniaudioImpl.cpp
    src/assets/audio/AudioNotificationQueue.cpp
)
target_include_directories(AzureAudioCodec SYSTEM PRIVATE ${MINIAUDIO_INCLUDE_DIR} "${STB_INCLUDE_DIR}")
target_link_libraries(AzureAudioCodec PUBLIC AzureFoundation PRIVATE Opus::opus OpusFile::opusfile)
if(WIN32)
    target_link_libraries(AzureAudioCodec PRIVATE winmm ole32 uuid mfplat mfreadwrite mfuuid propsys)
endif()

# CPU-side scene data needs Vulkan's sampler value types, not a device.
add_library(AzureAssets STATIC
    src/assets/AssetStreamQueue.cpp
    src/assets/GeneratorRegistry.cpp
    src/assets/PrimitiveGenerator.cpp
    src/assets/primitives/RoundPrimitives.cpp
    src/assets/MaterialData.cpp
    src/assets/SceneMaterialCache.cpp
    src/assets/MaterialGraph.cpp
    src/assets/Scene2D.cpp
    src/assets/TextureImportSettings.cpp
    src/assets/GltfLoader.cpp
    src/assets/GltfPrewarm.cpp
    src/assets/UnlitTextureLayers.cpp
    src/animation/AnimationBlend.cpp
    src/animation/ExpressionPose.cpp
    src/assets/MaterialPixelStorage.cpp
    src/assets/geometry/EmbeddedGltfWriter.cpp
    src/assets/GltfMaterials.cpp
    src/assets/EnvironmentUnlit.cpp
    src/assets/ToonEmissionTrack.cpp
    src/assets/GltfGeometry.cpp
    src/assets/GltfAnimation.cpp
)
target_include_directories(AzureAssets PRIVATE "${TINYGLTF_INCLUDE_DIR}" "${STB_INCLUDE_DIR}")
target_link_libraries(AzureAssets
    PUBLIC AzureImageCodec Vulkan::Headers
    PRIVATE ozz::ozz_animation ozz::ozz_base)

add_library(AzureAssetFormats STATIC
    src/assets/image/ImageEncoder.cpp
    src/assets/image/ImageFormatAdapter.cpp
    src/assets/audio/AudioEncoder.cpp
    src/assets/audio/AudioFormatAdapter.cpp
    src/assets/AssetFormatRegistry.cpp
    src/assets/AssetTransfer.cpp
    src/assets/AssetExportJob.cpp
    src/assets/model/ModelFormatAdapter.cpp
    src/assets/model/UsdaFormatAdapter.cpp
)
target_include_directories(AzureAssetFormats PRIVATE "${STB_INCLUDE_DIR}")
target_link_libraries(AzureAssetFormats
    PUBLIC AzureAssets AzureAudioCodec
    PRIVATE assimp::assimp Opus::opus mp3lame::mp3lame FLAC::FLAC Vorbis::vorbisenc
        OpenEXR::OpenEXR TIFF::TIFF WebP::webp ZLIB::ZLIB)

#include "scenes/mesh/MeshAssetLoader.hpp"
#include "assets/TextureMipChain.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/EnvironmentAsset.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/IrradianceGridGpuData.hpp"
#include "render/IrradianceResource.hpp"
#include "render/RenderMath.hpp"
#include "scene/RenderComponentSet.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
using namespace internal;

namespace {
struct StagingBuffer {
    rhi::IGpuAllocator& allocator;
    rhi::GpuBuffer buffer;
    ~StagingBuffer() { allocator.destroyBuffer(buffer); }
};
} // namespace

template <typename Pixels>
void mesh::MeshAssetLoader::uploadTextureData(const Pixels& pixels, const std::uint32_t width,
                                              const std::uint32_t height, const VkFormat format,
                                              const bool clampVertical, mesh::GpuTexture& texture,
                                              const std::uint32_t requestedMipLevels,
                                              TextureFilterSemantic semantic, float alphaCutoff,
                                              const TextureImportSettings* importSettings) {
    std::vector<std::uint8_t> filtered;
    unsigned mipLevels = requestedMipLevels;
    if (!data_.device.rhi->supportsSampledImage(format, !importSettings || importSettings->filter == "linear"))
        throw std::runtime_error("Device does not support the decoded texture sampling format");
    if constexpr (sizeof(typename std::decay_t<Pixels>::value_type) == 1) {
        const auto baseBytes = std::size_t(width) * height * 4;
        if (requestedMipLevels > 1 && pixels.size() > baseBytes) {
            std::size_t expected = 0;
            unsigned w = width, h = height;
            for (unsigned level = 0; level < requestedMipLevels; ++level) {
                expected += std::size_t(w) * h * 4;
                w = std::max(w / 2, 1U);
                h = std::max(h / 2, 1U);
            }
            if (pixels.size() != expected) throw std::invalid_argument("Authored texture mip storage is invalid");
            filtered.assign(pixels.begin(), pixels.end());
        } else if (requestedMipLevels == 1 && pixels.size() > baseBytes)
            filtered.assign(pixels.begin(), pixels.begin() + baseBytes);
        else if (requestedMipLevels == 0) {
            auto chain = buildTextureMipChain(pixels, width, height, semantic, alphaCutoff,
                                              !importSettings || importSettings->filter == "linear");
            filtered = std::move(chain.pixels);
            mipLevels = chain.levels;
        }
    }
    bool authoredHalfMips = false;
    if constexpr (sizeof(typename std::decay_t<Pixels>::value_type) == 2) {
        if (requestedMipLevels > 1 && pixels.size() > std::size_t(width) * height * 4) {
            std::size_t expected = 0;
            unsigned w = width, h = height;
            for (unsigned level = 0; level < requestedMipLevels; ++level) {
                expected += std::size_t(w) * h * 4;
                w = std::max(w / 2, 1U);
                h = std::max(h / 2, 1U);
            }
            if (pixels.size() != expected) throw std::invalid_argument("Authored HDR mip storage is invalid");
            authoredHalfMips = true;
        }
    }
    const bool cpuMips = !filtered.empty();
    const bool suppliedMips = cpuMips || authoredHalfMips;
    const VkDeviceSize size = static_cast<VkDeviceSize>(cpuMips ? filtered.size() : pixels.size()) *
                              sizeof(typename std::decay_t<Pixels>::value_type);
    StagingBuffer transfer{*data_.device.allocator,
                           data_.device.allocator->createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true)};
    auto& staging = transfer.buffer;
    std::memcpy(staging.mapped,
                cpuMips ? static_cast<const void*>(filtered.data()) : static_cast<const void*>(pixels.data()),
                static_cast<std::size_t>(size));
    data_.device.allocator->flush(staging, 0, size);
    texture.image = data_.device.allocator->createImage2D(
        width, height, format,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            (mipLevels > 1 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0) |
            (data_.device.rgba16fStorageImage && mipLevels > 1 && format == VK_FORMAT_R16G16B16A16_SFLOAT
                 ? VK_IMAGE_USAGE_STORAGE_BIT
                 : 0),
        mipLevels);
    data_.device.rhi->transitionImageLayout(texture.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels);
    data_.device.rhi->copyBufferToImage(staging, texture.image, width, height, suppliedMips ? mipLevels : 1,
                                        4 * sizeof(typename std::decay_t<Pixels>::value_type));
    if (mipLevels > 1 && !suppliedMips) {
        data_.device.rhi->generateMipmaps(texture.image, format, width, height, mipLevels);
    } else {
        data_.device.rhi->transitionImageLayout(texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mipLevels);
    }
    texture.view =
        data_.device.rhi->createImageView(texture.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels);
    rhi::SamplerDesc samplerDesc{};
    samplerDesc.addressU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.addressV = clampVertical ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.addressW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.maxLod = static_cast<float>(mipLevels - 1);
    samplerDesc.maxAnisotropy = clampVertical ? 1.0F : 8.0F;
    if (importSettings) samplerDesc = importSettings->sampler(mipLevels, 16);
    texture.sampler = data_.device.rhi->createSampler(samplerDesc);
}

void mesh::MeshAssetLoader::uploadEnvironment(const EnvironmentImage& image, GpuTexture& texture, const WorldRadiance* world) {
    const auto levels = image.authoredMipLevels ? image.authoredMipLevels : mesh::kEnvironmentMipLevels;
    uploadTextureData(image.rgba16f, image.width, image.height, VK_FORMAT_R16G16B16A16_SFLOAT, true, texture, levels);
    if (image.authoredMipLevels) {
        RuntimeDiagnostics::instance().info("render", "Environment: preserved authored HDR mip chain; runtime prefilter skipped");
    } else if (data_.device.rgba16fStorageImage) {
        createEnvironmentPrefilter(texture, world);
    } else {
        RuntimeDiagnostics::instance().info("render", "Character IBL: hardware mip fallback path");
    }
}

void mesh::MeshAssetLoader::createTexture() {

    const auto loadPpmTexture = [](const std::string& path) {
        std::ifstream stream(std::filesystem::u8path(path));
        if (!stream) {
            throw std::runtime_error("Could not open toon-ramp atlas: " + path);
        }
        std::string magic;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t maximum = 0;
        stream >> magic >> width >> height >> maximum;
        if (magic != "P3" || width < 8 || height != 10 || maximum != 255) {
            throw std::runtime_error("Invalid P3 toon-ramp atlas: " + path);
        }
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
        for (std::size_t pixel = 0; pixel < pixels.size() / 4; ++pixel) {
            std::uint32_t red = 0;
            std::uint32_t green = 0;
            std::uint32_t blue = 0;
            if (!(stream >> red >> green >> blue) || red > maximum || green > maximum || blue > maximum) {
                throw std::runtime_error("Invalid toon-ramp pixel data: " + path);
            }
            pixels[pixel * 4 + 0] = static_cast<std::uint8_t>(red);
            pixels[pixel * 4 + 1] = static_cast<std::uint8_t>(green);
            pixels[pixel * 4 + 2] = static_cast<std::uint8_t>(blue);
            pixels[pixel * 4 + 3] = 255;
        }
        std::string trailing;
        if (stream >> trailing) {
            throw std::runtime_error("Unexpected trailing toon-ramp data: " + path);
        }
        struct LoadedPpm {
            std::vector<std::uint8_t> pixels;
            std::uint32_t width;
            std::uint32_t height;
        };
        return LoadedPpm{std::move(pixels), width, height};
    };

    createEnvironment();
    data_.view.scene.irradianceVolume.validate();
    data_.lighting.indirectLight = SceneIndirectLight::create(data_.view.scene);
    const auto fieldBytes = data_.lighting.indirectLight
                                ? data_.lighting.indirectLight->rows().size() * sizeof(SceneIndirectLight::Row)
                                : 0;
    if (data_.lighting.indirectLight)
        RuntimeDiagnostics::instance().info(
            "render", "Dynamic irradiance: " + std::to_string(data_.lighting.indirectLight->linkCount()) +
                          " links, " + std::to_string(fieldBytes) + " bytes per slot");
    data_.lighting.irradianceVolume = {};
    data_.lighting.irradianceClipmap.reset();
    data_.lighting.irradianceClipmapDimensions = {1, 1, 1};
    std::vector<std::array<float, 4>> irradianceWords(4);
    if (data_.lighting.irradianceClipmapActive) {
        auto field = IrradianceClipmap::load(std::filesystem::u8path(data_.view.scene.irradianceVolume.asset));
        const auto bytes = sizeof(field.shaderParameters());
        if (data_.lighting.irradianceBufferBudget && bytes > data_.lighting.irradianceBufferBudget)
            throw std::runtime_error("Irradiance clipmap parameters exceed device storage buffer range");
        data_.lighting.irradianceClipmapDimensions = field.dimensions;
        data_.lighting.irradianceClipmap = std::make_unique<IrradianceClipmapGpu>(*data_.device.rhi, field);
        RuntimeDiagnostics::instance().info("render", "Irradiance clipmap: 3 layers, 6 volume textures");
    } else if (!data_.view.scene.irradianceVolume.variants.empty()) {
        VkDeviceSize capacity = 0;
        for (const auto& variant : data_.view.scene.irradianceVolume.variants) {
            const auto grid = IrradianceVolume::load(std::filesystem::u8path(variant.asset));
            auto rows = packIrradianceGridCells(grid);
            capacity = std::max<VkDeviceSize>(capacity, rows.size() * sizeof(rows[0]));
            if (data_.lighting.irradianceBufferBudget && capacity > data_.lighting.irradianceBufferBudget)
                throw std::runtime_error("Irradiance variant exceeds device storage buffer range");
            data_.lighting.irradianceVariants.push_back(
                {grid.origin, grid.spacing, grid.dimensions, grid.basis, std::move(rows)});
        }
        data_.lighting.grids.resize(mesh::kMaxFramesInFlight);
        data_.lighting.indirectLightOffset = capacity;
        capacity += fieldBytes;
        if (data_.lighting.irradianceBufferBudget && capacity > data_.lighting.irradianceBufferBudget)
            throw std::runtime_error("Irradiance fields exceed storage buffer range");
        data_.lighting.selections.assign(mesh::kMaxFramesInFlight, data_.lighting.irradianceVariants.size());
        for (auto& buffer : data_.lighting.grids)
            buffer = data_.device.allocator->createBuffer(capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        RuntimeDiagnostics::instance().info("render", "Irradiance grid variants: " +
                                                          std::to_string(data_.lighting.irradianceVariants.size()));
    } else if (!data_.view.scene.irradianceVolume.asset.empty()) {
        data_.lighting.irradianceVolume =
            IrradianceVolume::load(std::filesystem::u8path(data_.view.scene.irradianceVolume.asset));
        irradianceWords = packIrradianceGridCells(data_.lighting.irradianceVolume);
        RuntimeDiagnostics::instance().info(
            "render",
            "Irradiance volume: " + std::to_string(data_.lighting.irradianceVolume.cells.size()) + " samples");
    }
    if (data_.lighting.indirectLight && data_.lighting.irradianceVariants.empty()) {
        // Each slot retains its baked prefix. Only the dynamic tail is rewritten.
        const void* prefix = irradianceWords.data();
        data_.lighting.indirectLightOffset = irradianceWords.size() * sizeof(irradianceWords[0]);
        if (data_.lighting.irradianceClipmap) {
            const auto& parameters = data_.lighting.irradianceClipmap->parameters();
            prefix = parameters.mapped;
            data_.lighting.indirectLightOffset = parameters.size;
        }
        const auto capacity = data_.lighting.indirectLightOffset + fieldBytes;
        if (data_.lighting.irradianceBufferBudget && capacity > data_.lighting.irradianceBufferBudget)
            throw std::runtime_error("Irradiance fields exceed storage buffer range");
        data_.lighting.grids.resize(mesh::kMaxFramesInFlight);
        for (auto& buffer : data_.lighting.grids) {
            buffer = data_.device.allocator->createBuffer(capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            std::memcpy(buffer.mapped, prefix, data_.lighting.indirectLightOffset);
            data_.device.allocator->flush(buffer, 0, data_.lighting.indirectLightOffset);
        }
    } else if (!data_.lighting.irradianceClipmapActive && data_.lighting.irradianceVariants.empty()) {
        const auto irradianceBytes = irradianceWords.size() * sizeof(irradianceWords[0]);
        if (data_.lighting.irradianceBufferBudget && irradianceBytes > data_.lighting.irradianceBufferBudget)
            throw std::runtime_error("Irradiance volume exceeds device storage buffer range");
        data_.lighting.irradianceBuffer =
            data_.device.allocator->createBuffer(irradianceBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        std::memcpy(data_.lighting.irradianceBuffer.mapped, irradianceWords.data(), irradianceBytes);
        data_.device.allocator->flush(data_.lighting.irradianceBuffer, 0, irradianceBytes);
    }
    const auto toonRamp = loadPpmTexture(data_.bindings.rampAtlasPath);
    uploadTextureData(toonRamp.pixels, toonRamp.width, toonRamp.height, VK_FORMAT_R8G8B8A8_UNORM, true,
                      data_.bindings.toonRampTexture);
}

} // namespace azurerender

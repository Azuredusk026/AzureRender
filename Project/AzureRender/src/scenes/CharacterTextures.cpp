#include "scenes/mesh/MeshAssetLoader.hpp"
#include "assets/TextureMipChain.hpp"
#include "render/EnvironmentCubeTexture.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/ComputePass.hpp"
#include "render/EnvironmentAsset.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/IrradianceGridGpuData.hpp"
#include "render/IrradianceResource.hpp"
#include "render/RenderMath.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/ScopedShaderModule.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/ResidentEnvironment.hpp"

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
std::vector<std::uint16_t> makeProceduralEnvironment(std::uint32_t width, std::uint32_t height,
                                                     const SkySettings& settings) {
    constexpr float kPi = 3.14159265358979323846F;
    std::vector<std::uint16_t> pixels(static_cast<std::size_t>(width) * height * 4U);
    std::array<float, 3> sky = settings.color;
    const float skyLuma = sky[0] * 0.2126F + sky[1] * 0.7152F + sky[2] * 0.0722F;
    if (!(skyLuma > 1e-4F)) sky = scene::ResidentEnvironment{}.color;
    const bool night = sky[2] > sky[0] * 1.8F && sky[1] < 0.20F;
    const bool warm = sky[0] > sky[2] * 1.6F;
    const std::array<float, 3> horizon =
        warm ? std::array<float, 3>{1.0F, 0.32F, 0.12F} : std::array<float, 3>{0.78F, 0.90F, 1.0F};
    const std::array<float, 3> ground =
        night ? std::array<float, 3>{0.008F, 0.015F, 0.035F} : std::array<float, 3>{0.025F, 0.040F, 0.060F};
    const float intensity = std::max(settings.intensity, 0.05F);
    for (std::uint32_t y = 0; y < height; ++y) {
        const float v = (static_cast<float>(y) + 0.5F) / static_cast<float>(height);
        const float theta = v * kPi;
        const float directionY = std::cos(theta);
        const float skyAmount = std::clamp(directionY * 0.5F + 0.5F, 0.0F, 1.0F);
        const float horizonWeight = std::exp(-std::abs(directionY) * 7.0F);
        for (std::uint32_t x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5F) / static_cast<float>(width);
            const float phi = (u - 0.5F) * 2.0F * kPi;
            const float sun =
                std::pow(std::max(directionY, 0.0F), 220.0F) * (0.5F + 0.5F * std::max(std::cos(phi), 0.0F));
            const std::size_t pixel = (static_cast<std::size_t>(y) * width + x) * 4U;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                float color = ground[channel] * (1.0F - skyAmount) + sky[channel] * skyAmount;
                color = color * (1.0F - horizonWeight) + horizon[channel] * horizonWeight * 0.45F;
                if (!night) color += sun * (warm ? (channel == 0 ? 0.40F : 0.08F) : 0.18F);
                if (night && directionY > 0.05F) {
                    const auto hash = std::sin((static_cast<float>(x) + 17.0F) * 12.9898F +
                                               (static_cast<float>(y) + 3.0F) * 78.233F);
                    if (hash > 0.9985F) color += 0.65F;
                }
                pixels[pixel + channel] = environmentFloatToHalf(std::clamp(color * intensity, 0.0F, 32.0F));
            }
            pixels[pixel + 3] = environmentFloatToHalf(1.0F);
        }
    }
    return pixels;
}

bool hasEnvironmentSignal(const std::vector<std::uint16_t>& pixels) {
    for (std::size_t index = 0; index + 2 < pixels.size(); index += 4) {
        if ((pixels[index] & 0x7FFFU) > 0x0010U || (pixels[index + 1] & 0x7FFFU) > 0x0010U ||
            (pixels[index + 2] & 0x7FFFU) > 0x0010U) {
            return true;
        }
    }
    return false;
}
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
    rhi::GpuBuffer staging = data_.device.allocator->createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(staging.mapped,
                cpuMips ? static_cast<const void*>(filtered.data()) : static_cast<const void*>(pixels.data()),
                static_cast<std::size_t>(size));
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
    data_.device.allocator->destroyBuffer(staging);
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

    constexpr std::uint32_t kEnvironmentWidth = 512;
    constexpr std::uint32_t kEnvironmentHeight = 256;
    std::vector<std::uint16_t> environmentPixels;
    std::uint32_t environmentWidth = kEnvironmentWidth;
    std::uint32_t environmentHeight = kEnvironmentHeight;
    std::uint32_t authoredEnvironmentMips = 0;
    bool generatedEnvironment = false;
    if (!data_.bindings.environmentSource.path.empty()) {
        try {
            const EnvironmentImage environment = loadEnvironmentImage(data_.bindings.environmentSource);
            if (environment.projection != EnvironmentProjection::CubeFaces &&
                hasEnvironmentSignal(environment.rgba16f)) {
                environmentPixels = environment.rgba16f;
                environmentWidth = environment.width;
                environmentHeight = environment.height;
                authoredEnvironmentMips = environment.authoredMipLevels;
                azurerender::RuntimeDiagnostics::instance().print(
                    "asset", "Environment: " + environment.description + " (" + std::to_string(environmentWidth) +
                                 "x" + std::to_string(environmentHeight) + ")");
            }
        } catch (const std::exception& error) {
            azurerender::RuntimeDiagnostics::instance().warning("asset", "Environment fallback: " +
                                                                             std::string(error.what()));
        }
    }
    if (environmentPixels.empty()) {
        environmentWidth = kEnvironmentWidth;
        environmentHeight = kEnvironmentHeight;
        SkySettings sky = data_.view.settings ? data_.view.settings->sky : SkySettings{};
        for (const auto& node : data_.view.scene.nodes) {
            if (!node.renderComponents) continue;
            if (const auto* basis = node.renderComponents->get<scene::ResidentEnvironment>()) {
                sky.color = basis->color;
                sky.intensity = 1.F;
                RuntimeDiagnostics::instance().info("render", "Character IBL: resident level sky at unit gain");
                break;
            }
        }
        environmentPixels = makeProceduralEnvironment(environmentWidth, environmentHeight, sky);
        generatedEnvironment = true;
        azurerender::RuntimeDiagnostics::instance().warning(
            "asset", "Environment fallback: generated procedural sky for missing or zero HDR source");
    }
    uploadTextureData(environmentPixels, environmentWidth, environmentHeight, VK_FORMAT_R16G16B16A16_SFLOAT, true,
                      data_.bindings.environmentTexture,
                      authoredEnvironmentMips ? authoredEnvironmentMips : mesh::kEnvironmentMipLevels);
    if (authoredEnvironmentMips) {
        azurerender::RuntimeDiagnostics::instance().info(
            "render", "Environment: preserved authored HDR mip chain; runtime prefilter skipped");
    } else if (data_.device.rgba16fStorageImage) {
        createEnvironmentPrefilter();
    } else {
        azurerender::RuntimeDiagnostics::instance().info("render", "Character IBL: hardware mip fallback path");
    }

    data_.view.scene.reflectionProbe.validate();
    if (data_.bindings.probeFieldActive) {
        const auto fieldAsset =
            OctahedralEnvironment::load(std::filesystem::u8path(data_.view.scene.reflectionProbe.texture));
        const auto& field = *data_.view.scene.reflectionProbe.field;
        field.validate(fieldAsset.layers);
        const auto rows = field.gpuRows(fieldAsset.uvScaleOffset,
                                        fieldAsset.foldZeroSign == OctahedralEnvironment::FoldZeroSign::Positive);
        const auto bytes = VkDeviceSize(rows.size() * sizeof(ReflectionProbeField::Row));
        if (data_.lighting.irradianceBufferBudget && bytes > data_.lighting.irradianceBufferBudget)
            throw std::runtime_error("Reflection field parameters exceed device storage range");
        data_.bindings.probeFieldTexture =
            std::make_unique<OctahedralEnvironmentGpu>(*data_.device.rhi, fieldAsset);
        data_.bindings.probeFieldBuffer =
            data_.device.allocator->createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        std::memcpy(data_.bindings.probeFieldBuffer.mapped, rows.data(), std::size_t(bytes));
        data_.device.allocator->flush(data_.bindings.probeFieldBuffer, 0, bytes);
        RuntimeDiagnostics::instance().info("render", "Reflection field: " + std::to_string(field.probes.size()) +
                                                          " local probes");
    } else {
        EnvironmentImage probeImage;
        if (!data_.view.scene.reflectionProbe.texture.empty()) {
            try {
                probeImage =
                    loadEnvironmentImage({data_.view.scene.reflectionProbe.texture, EnvironmentProjection::Auto});
                if (!hasEnvironmentSignal(probeImage.rgba16f)) {
                    throw std::runtime_error("reflection probe contains no nonzero HDR signal");
                }
                RuntimeDiagnostics::instance().info("render", "Local reflection probe: " + probeImage.description);
            } catch (const std::exception& error) {
                probeImage.width = environmentWidth;
                probeImage.height = environmentHeight;
                probeImage.authoredMipLevels = generatedEnvironment ? 0 : authoredEnvironmentMips;
                probeImage.projection = EnvironmentProjection::Equirectangular;
                probeImage.rgba16f = environmentPixels;
                RuntimeDiagnostics::instance().warning("render",
                                                       "Reflection probe fallback: " + std::string(error.what()) +
                                                           "; using shared procedural environment");
            }
        } else {
            probeImage.width = environmentWidth;
            probeImage.height = environmentHeight;
            probeImage.authoredMipLevels = generatedEnvironment ? 0 : authoredEnvironmentMips;
            probeImage.projection = EnvironmentProjection::Equirectangular;
            probeImage.rgba16f = environmentPixels;
            RuntimeDiagnostics::instance().info("render",
                                                "Reflection probe fallback: shared procedural environment");
        }
        data_.bindings.environmentCube =
            std::make_unique<EnvironmentCubeTexture>(*data_.device.rhi, std::move(probeImage));
    }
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

void mesh::MeshAssetLoader::createEnvironmentPrefilter() {
    if (data_.bindings.environmentTexture.image.image == VK_NULL_HANDLE ||
        data_.bindings.environmentTexture.view == VK_NULL_HANDLE || mesh::kEnvironmentMipLevels < 2) {
        return;
    }
    constexpr VkShaderStageFlags kCompute = VK_SHADER_STAGE_COMPUTE_BIT;
    data_.bindings.iblPrefilterSetLayout = data_.device.rhi->createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kCompute},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, kCompute},
    });
    const std::uint32_t prefilterCount = mesh::kEnvironmentMipLevels - 1;
    rhi::DescriptorPoolDesc pool{};
    pool.sizes = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, prefilterCount},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, prefilterCount},
    };
    pool.maxSets = prefilterCount;
    data_.bindings.iblPrefilterPool = data_.device.rhi->createDescriptorPool(pool);
    data_.bindings.iblPrefilterSets = data_.device.rhi->allocateDescriptorSets(
        data_.bindings.iblPrefilterPool, data_.bindings.iblPrefilterSetLayout, prefilterCount);

    data_.bindings.environmentBaseMipView =
        data_.device.rhi->createImageView(data_.bindings.environmentTexture.image.image,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, 0);
    data_.bindings.environmentPrefilterViews.reserve(prefilterCount);
    for (std::uint32_t level = 1; level < mesh::kEnvironmentMipLevels; ++level) {
        const VkImageView destinationView =
            data_.device.rhi->createImageView(data_.bindings.environmentTexture.image.image,
                                              VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, level);
        data_.bindings.environmentPrefilterViews.push_back(destinationView);
        const std::size_t setIndex = level - 1;

        rhi::DescriptorImageWrite source{};
        source.set = data_.bindings.iblPrefilterSets[setIndex];
        source.binding = 0;
        source.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        source.view = data_.bindings.environmentBaseMipView;
        source.sampler = data_.bindings.environmentTexture.sampler;
        source.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        data_.device.rhi->writeDescriptorImage(source);

        rhi::DescriptorImageWrite destination{};
        destination.set = data_.bindings.iblPrefilterSets[setIndex];
        destination.binding = 1;
        destination.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        destination.view = destinationView;
        destination.layout = VK_IMAGE_LAYOUT_GENERAL;
        data_.device.rhi->writeDescriptorImage(destination);
    }

    {
        const auto code = readBinaryFile(data_.bindings.shaderDirectory + "/ibl_prefilter.comp.spv");
        const rhi::ScopedShaderModule shader(*data_.device.rhi, code);
        const rhi::PushConstantRangeDesc pushRange{VK_SHADER_STAGE_COMPUTE_BIT,
                                                   sizeof(mesh::IblPrefilterPushConstants)};
        data_.bindings.iblPrefilterPipelineLayout =
            data_.device.rhi->createPipelineLayout(data_.bindings.iblPrefilterSetLayout, &pushRange);
        data_.bindings.iblPrefilterPipeline =
            data_.device.rhi->createComputePipeline({shader.get(), data_.bindings.iblPrefilterPipelineLayout});
    }

    data_.device.rhi->executeOneShot([this](rhi::ICommandRecorder& commands) {
        for (std::uint32_t level = 1; level < mesh::kEnvironmentMipLevels; ++level) {
            rhi::ImageBarrierDesc toStorage{};
            toStorage.image = data_.bindings.environmentTexture.image.image;
            toStorage.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toStorage.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            toStorage.mipLevels = 1;
            toStorage.baseMipLevel = level;
            toStorage.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            toStorage.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toStorage.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toStorage.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            commands.imageBarrier(toStorage);

            commands.bindComputePipeline(data_.bindings.iblPrefilterPipeline);
            commands.bindComputeDescriptorSet(data_.bindings.iblPrefilterPipelineLayout,
                                              data_.bindings.iblPrefilterSets[level - 1]);
            const mesh::IblPrefilterPushConstants parameters{
                static_cast<float>(level) / static_cast<float>(mesh::kEnvironmentMipLevels - 1),
                mesh::kIblPrefilterSamples,
            };
            commands.pushConstants(data_.bindings.iblPrefilterPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                   &parameters, sizeof(parameters));
            const VkExtent3D extent = {
                std::max(data_.bindings.environmentTexture.image.width >> level, 1U),
                std::max(data_.bindings.environmentTexture.image.height >> level, 1U),
                1,
            };
            commands.dispatch((extent.width + 7) / 8, (extent.height + 7) / 8, 1);

            rhi::ImageBarrierDesc toSampled{};
            toSampled.image = data_.bindings.environmentTexture.image.image;
            toSampled.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            toSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toSampled.mipLevels = 1;
            toSampled.baseMipLevel = level;
            toSampled.srcStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toSampled.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            toSampled.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            toSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            commands.imageBarrier(toSampled);
        }
    });
    azurerender::RuntimeDiagnostics::instance().info("render",
                                                     "Character IBL: GPU-prefiltered environment mip chain");
}

} // namespace azurerender

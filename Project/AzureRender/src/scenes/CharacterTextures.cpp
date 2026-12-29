#include "scenes/CharacterSceneRenderer.hpp"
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
    const std::array<float, 3> horizon = warm ? std::array<float, 3>{1.0F, 0.32F, 0.12F}
                                               : std::array<float, 3>{0.78F, 0.90F, 1.0F};
    const std::array<float, 3> ground = night ? std::array<float, 3>{0.008F, 0.015F, 0.035F}
                                               : std::array<float, 3>{0.025F, 0.040F, 0.060F};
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
            const float sun = std::pow(std::max(directionY, 0.0F), 220.0F) *
                              (0.5F + 0.5F * std::max(std::cos(phi), 0.0F));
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
        if ((pixels[index] & 0x7FFFU) > 0x0010U ||
            (pixels[index + 1] & 0x7FFFU) > 0x0010U ||
            (pixels[index + 2] & 0x7FFFU) > 0x0010U) {
            return true;
        }
    }
    return false;
}
} // namespace

template <typename Pixels>
void CharacterSceneRenderer::uploadTextureData(const Pixels& pixels, const std::uint32_t width,
                                               const std::uint32_t height, const VkFormat format,
                                               const bool clampVertical, mesh::GpuTexture& texture,
                                               const std::uint32_t requestedMipLevels,
                                               TextureFilterSemantic semantic, float alphaCutoff,
                                               const TextureImportSettings* importSettings) {
    std::vector<std::uint8_t> filtered;
    unsigned mipLevels = requestedMipLevels;
    if (!device_.rhi->supportsSampledImage(format, !importSettings || importSettings->filter == "linear"))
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
    rhi::GpuBuffer staging = device_.allocator->createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(staging.mapped,
                cpuMips ? static_cast<const void*>(filtered.data()) : static_cast<const void*>(pixels.data()),
                static_cast<std::size_t>(size));
    texture.image = device_.allocator->createImage2D(
        width, height, format,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            (mipLevels > 1 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0) |
            (device_.rgba16fStorageImage && mipLevels > 1 && format == VK_FORMAT_R16G16B16A16_SFLOAT
                 ? VK_IMAGE_USAGE_STORAGE_BIT
                 : 0),
        mipLevels);
    device_.rhi->transitionImageLayout(texture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                mipLevels);
    device_.rhi->copyBufferToImage(staging, texture.image, width, height, suppliedMips ? mipLevels : 1,
                            4 * sizeof(typename std::decay_t<Pixels>::value_type));
    if (mipLevels > 1 && !suppliedMips) {
        device_.rhi->generateMipmaps(texture.image, format, width, height, mipLevels);
    } else {
        device_.rhi->transitionImageLayout(texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mipLevels);
    }
    device_.allocator->destroyBuffer(staging);
    texture.view = device_.rhi->createImageView(texture.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels);
    rhi::SamplerDesc samplerDesc{};
    samplerDesc.addressU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.addressV = clampVertical ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.addressW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.maxLod = static_cast<float>(mipLevels - 1);
    samplerDesc.maxAnisotropy = clampVertical ? 1.0F : 8.0F;
    if (importSettings) samplerDesc = importSettings->sampler(mipLevels, 16);
    texture.sampler = device_.rhi->createSampler(samplerDesc);
}

void CharacterSceneRenderer::createTexture() {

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
    if (!bindings_.environmentSource.path.empty()) {
        try {
            const EnvironmentImage environment = loadEnvironmentImage(bindings_.environmentSource);
            if (environment.projection != EnvironmentProjection::CubeFaces && hasEnvironmentSignal(environment.rgba16f)) {
                environmentPixels = environment.rgba16f;
                environmentWidth = environment.width;
                environmentHeight = environment.height;
                authoredEnvironmentMips = environment.authoredMipLevels;
                azurerender::RuntimeDiagnostics::instance().print(
                    "asset", "Environment: " + environment.description + " (" + std::to_string(environmentWidth) + "x" +
                                 std::to_string(environmentHeight) + ")");
            }
        } catch (const std::exception& error) {
            azurerender::RuntimeDiagnostics::instance().warning("asset", "Environment fallback: " + std::string(error.what()));
        }
    }
    if (environmentPixels.empty()) {
        environmentWidth = kEnvironmentWidth;
        environmentHeight = kEnvironmentHeight;
        SkySettings sky = view_.settings ? view_.settings->sky : SkySettings{};
        for (const auto& node : view_.scene.nodes) {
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
                      bindings_.environmentTexture,
                      authoredEnvironmentMips ? authoredEnvironmentMips : mesh::kEnvironmentMipLevels);
    if (authoredEnvironmentMips) {
        azurerender::RuntimeDiagnostics::instance().info(
            "render", "Environment: preserved authored HDR mip chain; runtime prefilter skipped");
    } else if (device_.rgba16fStorageImage) {
        createEnvironmentPrefilter();
    } else {
        azurerender::RuntimeDiagnostics::instance().info("render", "Character IBL: hardware mip fallback path");
    }

    view_.scene.reflectionProbe.validate();
    if (bindings_.probeFieldActive) {
        const auto fieldAsset =
            OctahedralEnvironment::load(std::filesystem::u8path(view_.scene.reflectionProbe.texture));
        const auto& field = *view_.scene.reflectionProbe.field;
        field.validate(fieldAsset.layers);
        const auto rows = field.gpuRows(fieldAsset.uvScaleOffset,
                                        fieldAsset.foldZeroSign == OctahedralEnvironment::FoldZeroSign::Positive);
        const auto bytes = VkDeviceSize(rows.size() * sizeof(ReflectionProbeField::Row));
        if (lighting_.irradianceBufferBudget && bytes > lighting_.irradianceBufferBudget)
            throw std::runtime_error("Reflection field parameters exceed device storage range");
        bindings_.probeFieldTexture = std::make_unique<OctahedralEnvironmentGpu>(*device_.rhi, fieldAsset);
        bindings_.probeFieldBuffer = device_.allocator->createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        std::memcpy(bindings_.probeFieldBuffer.mapped, rows.data(), std::size_t(bytes));
        device_.allocator->flush(bindings_.probeFieldBuffer, 0, bytes);
        RuntimeDiagnostics::instance().info("render", "Reflection field: " + std::to_string(field.probes.size()) +
                                                          " local probes");
    } else {
        EnvironmentImage probeImage;
        if (!view_.scene.reflectionProbe.texture.empty()) {
            try {
                probeImage = loadEnvironmentImage({view_.scene.reflectionProbe.texture, EnvironmentProjection::Auto});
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
                RuntimeDiagnostics::instance().warning(
                    "render", "Reflection probe fallback: " + std::string(error.what()) +
                                 "; using shared procedural environment");
            }
        } else {
            probeImage.width = environmentWidth;
            probeImage.height = environmentHeight;
            probeImage.authoredMipLevels = generatedEnvironment ? 0 : authoredEnvironmentMips;
            probeImage.projection = EnvironmentProjection::Equirectangular;
            probeImage.rgba16f = environmentPixels;
            RuntimeDiagnostics::instance().info("render", "Reflection probe fallback: shared procedural environment");
        }
        bindings_.environmentCube = std::make_unique<EnvironmentCubeTexture>(*device_.rhi, std::move(probeImage));
    }
    view_.scene.irradianceVolume.validate();
    lighting_.indirectLight = SceneIndirectLight::create(view_.scene);
    const auto fieldBytes = lighting_.indirectLight ? lighting_.indirectLight->rows().size() * sizeof(SceneIndirectLight::Row) : 0;
    if (lighting_.indirectLight)
        RuntimeDiagnostics::instance().info("render", "Dynamic irradiance: " +
            std::to_string(lighting_.indirectLight->linkCount()) + " links, " + std::to_string(fieldBytes) + " bytes per slot");
    lighting_.irradianceVolume = {};
    lighting_.irradianceClipmap.reset();
    lighting_.irradianceClipmapDimensions = {1, 1, 1};
    std::vector<std::array<float, 4>> irradianceWords(4);
    if (lighting_.irradianceClipmapActive) {
        auto field = IrradianceClipmap::load(std::filesystem::u8path(view_.scene.irradianceVolume.asset));
        const auto bytes = sizeof(field.shaderParameters());
        if (lighting_.irradianceBufferBudget && bytes > lighting_.irradianceBufferBudget)
            throw std::runtime_error("Irradiance clipmap parameters exceed device storage buffer range");
        lighting_.irradianceClipmapDimensions = field.dimensions;
        lighting_.irradianceClipmap = std::make_unique<IrradianceClipmapGpu>(*device_.rhi, field);
        RuntimeDiagnostics::instance().info("render", "Irradiance clipmap: 3 layers, 6 volume textures");
    } else if (!view_.scene.irradianceVolume.variants.empty()) {
        VkDeviceSize capacity = 0;
        for (const auto& variant : view_.scene.irradianceVolume.variants) {
            const auto grid = IrradianceVolume::load(std::filesystem::u8path(variant.asset));
            auto rows = packIrradianceGridCells(grid);
            capacity = std::max<VkDeviceSize>(capacity, rows.size() * sizeof(rows[0]));
            if (lighting_.irradianceBufferBudget && capacity > lighting_.irradianceBufferBudget)
                throw std::runtime_error("Irradiance variant exceeds device storage buffer range");
            lighting_.irradianceVariants.push_back(
                {grid.origin, grid.spacing, grid.dimensions, grid.basis, std::move(rows)});
        }
        lighting_.grids.resize(mesh::kMaxFramesInFlight);
        lighting_.indirectLightOffset = capacity;
        capacity += fieldBytes;
        if (lighting_.irradianceBufferBudget && capacity > lighting_.irradianceBufferBudget)
            throw std::runtime_error("Irradiance fields exceed storage buffer range");
        lighting_.selections.assign(mesh::kMaxFramesInFlight, lighting_.irradianceVariants.size());
        for (auto& buffer : lighting_.grids)
            buffer = device_.allocator->createBuffer(capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        RuntimeDiagnostics::instance().info("render", "Irradiance grid variants: " +
                                                          std::to_string(lighting_.irradianceVariants.size()));
    } else if (!view_.scene.irradianceVolume.asset.empty()) {
        lighting_.irradianceVolume = IrradianceVolume::load(std::filesystem::u8path(view_.scene.irradianceVolume.asset));
        irradianceWords = packIrradianceGridCells(lighting_.irradianceVolume);
        RuntimeDiagnostics::instance().info(
            "render", "Irradiance volume: " + std::to_string(lighting_.irradianceVolume.cells.size()) + " samples");
    }
    if (lighting_.indirectLight && lighting_.irradianceVariants.empty()) {
        // Each slot retains its baked prefix. Only the dynamic tail is rewritten.
        const void* prefix = irradianceWords.data();
        lighting_.indirectLightOffset = irradianceWords.size() * sizeof(irradianceWords[0]);
        if (lighting_.irradianceClipmap) {
            const auto& parameters = lighting_.irradianceClipmap->parameters();
            prefix = parameters.mapped;
            lighting_.indirectLightOffset = parameters.size;
        }
        const auto capacity = lighting_.indirectLightOffset + fieldBytes;
        if (lighting_.irradianceBufferBudget && capacity > lighting_.irradianceBufferBudget)
            throw std::runtime_error("Irradiance fields exceed storage buffer range");
        lighting_.grids.resize(mesh::kMaxFramesInFlight);
        for (auto& buffer : lighting_.grids) {
            buffer = device_.allocator->createBuffer(capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            std::memcpy(buffer.mapped, prefix, lighting_.indirectLightOffset);
            device_.allocator->flush(buffer, 0, lighting_.indirectLightOffset);
        }
    } else if (!lighting_.irradianceClipmapActive && lighting_.irradianceVariants.empty()) {
        const auto irradianceBytes = irradianceWords.size() * sizeof(irradianceWords[0]);
        if (lighting_.irradianceBufferBudget && irradianceBytes > lighting_.irradianceBufferBudget)
            throw std::runtime_error("Irradiance volume exceeds device storage buffer range");
        lighting_.irradianceBuffer = device_.allocator->createBuffer(irradianceBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        std::memcpy(lighting_.irradianceBuffer.mapped, irradianceWords.data(), irradianceBytes);
        device_.allocator->flush(lighting_.irradianceBuffer, 0, irradianceBytes);
    }
    const auto toonRamp = loadPpmTexture(bindings_.rampAtlasPath);
    uploadTextureData(toonRamp.pixels, toonRamp.width, toonRamp.height, VK_FORMAT_R8G8B8A8_UNORM, true,
                      bindings_.toonRampTexture);
}

void CharacterSceneRenderer::createEnvironmentPrefilter() {
    if (bindings_.environmentTexture.image.image == VK_NULL_HANDLE || bindings_.environmentTexture.view == VK_NULL_HANDLE ||
        mesh::kEnvironmentMipLevels < 2) {
        return;
    }
    constexpr VkShaderStageFlags kCompute = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings_.iblPrefilterSetLayout = device_.rhi->createDescriptorSetLayout({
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
    bindings_.iblPrefilterPool = device_.rhi->createDescriptorPool(pool);
    bindings_.iblPrefilterSets = device_.rhi->allocateDescriptorSets(bindings_.iblPrefilterPool, bindings_.iblPrefilterSetLayout, prefilterCount);

    bindings_.environmentBaseMipView = device_.rhi->createImageView(
        bindings_.environmentTexture.image.image, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, 0);
    bindings_.environmentPrefilterViews.reserve(prefilterCount);
    for (std::uint32_t level = 1; level < mesh::kEnvironmentMipLevels; ++level) {
        const VkImageView destinationView = device_.rhi->createImageView(
            bindings_.environmentTexture.image.image, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, level);
        bindings_.environmentPrefilterViews.push_back(destinationView);
        const std::size_t setIndex = level - 1;

        rhi::DescriptorImageWrite source{};
        source.set = bindings_.iblPrefilterSets[setIndex];
        source.binding = 0;
        source.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        source.view = bindings_.environmentBaseMipView;
        source.sampler = bindings_.environmentTexture.sampler;
        source.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        device_.rhi->writeDescriptorImage(source);

        rhi::DescriptorImageWrite destination{};
        destination.set = bindings_.iblPrefilterSets[setIndex];
        destination.binding = 1;
        destination.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        destination.view = destinationView;
        destination.layout = VK_IMAGE_LAYOUT_GENERAL;
        device_.rhi->writeDescriptorImage(destination);
    }

    {
        const auto code = readBinaryFile(bindings_.shaderDirectory + "/ibl_prefilter.comp.spv");
        const rhi::ScopedShaderModule shader(*device_.rhi, code);
        const rhi::PushConstantRangeDesc pushRange{VK_SHADER_STAGE_COMPUTE_BIT,
                                                   sizeof(mesh::IblPrefilterPushConstants)};
        bindings_.iblPrefilterPipelineLayout = device_.rhi->createPipelineLayout(bindings_.iblPrefilterSetLayout, &pushRange);
        bindings_.iblPrefilterPipeline = device_.rhi->createComputePipeline({shader.get(), bindings_.iblPrefilterPipelineLayout});
    }

    device_.rhi->executeOneShot([this](rhi::ICommandRecorder& commands) {
        for (std::uint32_t level = 1; level < mesh::kEnvironmentMipLevels; ++level) {
            rhi::ImageBarrierDesc toStorage{};
            toStorage.image = bindings_.environmentTexture.image.image;
            toStorage.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toStorage.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            toStorage.mipLevels = 1;
            toStorage.baseMipLevel = level;
            toStorage.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            toStorage.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toStorage.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toStorage.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            commands.imageBarrier(toStorage);

            commands.bindComputePipeline(bindings_.iblPrefilterPipeline);
            commands.bindComputeDescriptorSet(bindings_.iblPrefilterPipelineLayout, bindings_.iblPrefilterSets[level - 1]);
            const mesh::IblPrefilterPushConstants parameters{
                static_cast<float>(level) / static_cast<float>(mesh::kEnvironmentMipLevels - 1),
                mesh::kIblPrefilterSamples,
            };
            commands.pushConstants(bindings_.iblPrefilterPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, &parameters,
                                   sizeof(parameters));
            const VkExtent3D extent = {
                std::max(bindings_.environmentTexture.image.width >> level, 1U),
                std::max(bindings_.environmentTexture.image.height >> level, 1U),
                1,
            };
            commands.dispatch((extent.width + 7) / 8, (extent.height + 7) / 8, 1);

            rhi::ImageBarrierDesc toSampled{};
            toSampled.image = bindings_.environmentTexture.image.image;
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

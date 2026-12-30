#include "scenes/mesh/MeshAssetLoader.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/ResidentEnvironment.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <utility>

namespace azurerender {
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

EnvironmentImage readEnvironment(const SceneEnvironmentSource& source, const SkySettings& sky,
                                 const scene::SceneDescription& scene) {
    if (!source.path.empty()) {
        try {
            auto image = loadEnvironmentImage(source);
            if (image.projection != EnvironmentProjection::CubeFaces && hasEnvironmentSignal(image.rgba16f)) {
                RuntimeDiagnostics::instance().print("asset", "Environment: " + image.description + " (" +
                    std::to_string(image.width) + "x" + std::to_string(image.height) + ")");
                return image;
            }
        } catch (const std::exception& error) {
            if (sky.world.selected()) throw;
            RuntimeDiagnostics::instance().warning("asset", "Environment fallback: " + std::string(error.what()));
        }
    }
    if (sky.world.selected())
        throw std::invalid_argument("Selected studio light contains no equirectangular radiance");
    auto basis = sky;
    for (const auto& node : scene.nodes) {
        if (!node.renderComponents) continue;
        if (const auto* resident = node.renderComponents->get<scene::ResidentEnvironment>()) {
            basis.color = resident->color;
            basis.intensity = 1.F;
            RuntimeDiagnostics::instance().info("render", "Character IBL: resident level sky at unit gain");
            break;
        }
    }
    EnvironmentImage image;
    image.width = 512;
    image.height = 256;
    image.rgba16f = makeProceduralEnvironment(image.width, image.height, basis);
    RuntimeDiagnostics::instance().warning("asset", "Environment fallback: generated procedural sky for missing or zero HDR source");
    return image;
}

// A failed upload owns only its candidate. On publication this guard takes
// the retired map and releases it after the last descriptor references it.
struct EnvironmentCandidate {
    RenderDeviceContext& device;
    mesh::GpuTexture map{};
    ~EnvironmentCandidate() {
        if (map.sampler) device.rhi->destroySampler(map.sampler);
        if (map.view) device.rhi->destroyImageView(map.view);
        device.allocator->destroyImage(map.image);
    }
};
} // namespace

bool mesh::MeshAssetLoader::acceptsStudioLight(const SkySettings& sky) const {
    // A local probe can fall back to the loaded panorama. Reconstruct the
    // pair together whenever a probe asset, field or custom sky is involved.
    return state_ == State::Ready && !data_.view.features.depthOnly && sky.world.selected() &&
           sky.world.radiance && data_.view.scene.reflectionProbe.texture.empty() &&
           !data_.bindings.probeFieldActive && !data_.bindings.sky && !sky.material;
}

void mesh::MeshAssetLoader::replaceStudioLight(const SkySettings& sky, const EnvironmentImage& image) {
    if (!acceptsStudioLight(sky)) throw std::logic_error("Mesh requires a full environment reload");
    SceneEnvironmentSource source{sky.world.radiance->path, EnvironmentProjection::Equirectangular};
    auto nextSky = sky;
    if (image.projection == EnvironmentProjection::CubeFaces || !hasEnvironmentSignal(image.rgba16f))
        throw std::invalid_argument("Selected studio light contains no equirectangular radiance");
    RuntimeDiagnostics::instance().print("asset", "Environment: " + image.description + " (" +
        std::to_string(image.width) + "x" + std::to_string(image.height) + ")");
    EnvironmentCandidate candidate{data_.device};
    uploadEnvironment(image, candidate.map, sky.world.radiance.get());
    auto& bindings = data_.bindings;
    auto& current = bindings.environmentTexture;
    SceneDescriptorWriter::updateEnvironment(*data_.device.rhi, bindings.descriptors, bindings.bindlessTextures,
        {current.view, current.sampler}, {candidate.map.view, candidate.map.sampler});
    std::swap(current, candidate.map);
    bindings.environmentSource = std::move(source);
    data_.view.frameSettings.sky = std::move(nextSky);
}

void mesh::MeshAssetLoader::createEnvironment() {
    const auto sky = data_.view.settings ? data_.view.settings->sky : SkySettings{};
    const auto world = readEnvironment(data_.bindings.environmentSource, sky, data_.view.scene);
    uploadEnvironment(world, data_.bindings.environmentTexture, sky.world.radiance.get());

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
                probeImage.width = world.width;
                probeImage.height = world.height;
                probeImage.authoredMipLevels = world.authoredMipLevels;
                probeImage.projection = EnvironmentProjection::Equirectangular;
                probeImage.rgba16f = world.rgba16f;
                RuntimeDiagnostics::instance().warning("render",
                                                       "Reflection probe fallback: " + std::string(error.what()) +
                                                           "; using shared procedural environment");
            }
        } else if (sky.world.selected()) {
            // A disabled local probe still needs a valid descriptor. Global IBL
            // samples the panorama directly, so it needs no duplicate cube.
            probeImage.width = probeImage.height = 1;
            probeImage.projection = EnvironmentProjection::CubeFaces;
            probeImage.rgba16f.resize(6 * 4);
            for (unsigned i = 3; i < probeImage.rgba16f.size(); i += 4)
                probeImage.rgba16f[i] = environmentFloatToHalf(1.F);
        } else {
            probeImage.width = world.width;
            probeImage.height = world.height;
            probeImage.authoredMipLevels = world.authoredMipLevels;
            probeImage.projection = EnvironmentProjection::Equirectangular;
            probeImage.rgba16f = world.rgba16f;
            RuntimeDiagnostics::instance().info("render",
                                                "Reflection probe fallback: shared procedural environment");
        }
        data_.bindings.environmentCube =
            std::make_unique<EnvironmentCubeTexture>(*data_.device.rhi, std::move(probeImage));
    }
}
} // namespace azurerender
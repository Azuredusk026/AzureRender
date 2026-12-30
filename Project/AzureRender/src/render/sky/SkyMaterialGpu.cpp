#include "render/sky/SkyMaterialGpu.hpp"
#include "assets/image/ImageCodec.hpp"
#include <cstring>

namespace azurerender {
namespace {
using Vec = std::array<float, 4>;
struct alignas(16) Uniform {
    SkyViewData camera;
    Vec filter, stars, scatter, galaxyLow, galaxyMid, galaxyHigh;
    Vec cloudFilter, sunFilter, shape, high;
    std::array<Vec, 5> fog;
    Vec distances, fogShape, variation, flare, oppositeFlare;
    Vec skyDome, cloudDome, starTiles;
};
static_assert(sizeof(Uniform) == (16 + 23) * 16);

Uniform parameters(const SkyViewData& view, const SkyMaterial& material, float farPlane) {
    const auto pack = [](const auto& c, float w) { return Vec{c[0], c[1], c[2], w}; };
    const auto& s = material.sky;
    const auto& c = material.clouds;
    const auto& f = material.fog;
    std::uint32_t present = 0;
    for (std::size_t i = 0; i < material.images->assets.size(); ++i)
        if (!material.images->assets[i].empty()) present |= 1u << i;
    const auto dome = [](const SkyMaterial::Dome& d) {
        const float angle = d.rotationDegrees * .01745329252F;
        return Vec{d.radius * std::cos(angle), d.radius * std::sin(angle), d.center[0], d.center[1]};
    };
    SkyViewData camera = view;
    // Sky mode and backdrop were resolved on the host. The material
    // shader receives the axial far distance for the current view.
    camera.parameters[0] = farPlane;
    camera.parameters[3] = c.cutoff;
    return {camera,
            pack(s.filter, s.saturation),
            pack(s.stars, s.exponent),
            pack(s.scatter, s.value),
            pack(s.galaxyLow, s.galaxyIntensity),
            pack(s.galaxyMid, c.coverage),
            pack(s.galaxyHigh, static_cast<float>(present)),
            pack(c.filter, c.mainScale),
            pack(c.sunFilter, c.detailScale),
            {c.detailAmount * .01F, c.cohesion, c.thickness, c.altoScale},
            {c.cirrus, c.altocumulus, c.cirrostratus, c.chemtrails},
            f.colors,
            f.distances,
            {f.density, f.intensity, f.height, f.smoothness},
            {f.variationAmount, f.variationScale, f.variationDistance, f.flareSquish},
            pack(f.flareColor, f.flareIntensity),
            pack(f.oppositeFlareColor, f.flareFalloff),
            dome(s.dome),
            dome(c.dome),
            pack(s.galaxyTiling, s.starTiling)};
}

SampledTextureBinding upload(SampledTextureCache& cache, const std::filesystem::path& path, std::uint32_t limit,
                             bool srgb) {
    auto image = decodeImageFile(path);
    if (!image.width || !image.height) throw std::invalid_argument("Empty sky map: " + path.u8string());
    SampledTextureUpload info;
    if (srgb) {
        info.format = VK_FORMAT_R8G8B8A8_SRGB;
        info.semantic = TextureFilterSemantic::Srgb;
    }
    info.width = image.width;
    info.height = image.height;
    auto pixels = convertImageToRgba8(std::move(image), false).pixels;
    if (std::max(info.width, info.height) > limit) {
        // Select a filtered level, preserving subpixel star energy, including
        // the odd last row/column. Filter sRGB sources in linear light.
        const auto chain = buildTextureMipChain(pixels, info.width, info.height, info.semantic);
        std::size_t start = 0;
        while (std::max(info.width, info.height) > limit) {
            start += std::size_t(info.width) * info.height * 4;
            info.width = std::max(info.width / 2, 1u);
            info.height = std::max(info.height / 2, 1u);
        }
        pixels.assign(chain.pixels.begin() + start,
                      chain.pixels.begin() + start + std::size_t(info.width) * info.height * 4);
    }
    return cache.acquire(std::move(pixels), info);
}
} // namespace

SkyMaterialGpu::SkyMaterialGpu(rhi::IRhi& backend, rhi::IGpuAllocator& allocator)
    : rhi_(backend), allocator_(allocator), textures_(allocator, backend) {
}
SkyMaterialGpu::~SkyMaterialGpu() {
    if (layout_) rhi_.destroyPipelineLayout(layout_);
    if (pool_) rhi_.destroyDescriptorPool(pool_);
    if (setLayout_) rhi_.destroyDescriptorSetLayout(setLayout_);
    for (auto& slot : slots_)
        if (slot.uniform.buffer) allocator_.destroyBuffer(slot.uniform);
}
void SkyMaterialGpu::load(const SkyMaterial& material, std::uint32_t slots) {
    if (images_ || !slots) throw std::logic_error("Invalid sky material lifetime");
    validateSkyMaterial(material);
    images_ = material.images;
    constexpr std::uint32_t count = static_cast<std::uint32_t>(SkyImages::names.size());
    std::array<SampledTextureBinding, count> maps{};
    std::vector<rhi::DescriptorBindingDesc> bindings{
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT}};
    for (std::uint32_t i = 0; i < count; ++i) {
        bindings.push_back({1 + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT});
        if (images_->assets[i].empty()) {
            SampledTextureUpload info;
            info.width = info.height = 1;
            maps[i] = textures_.acquire(std::vector<std::uint8_t>{0, 0, 0, 255}, info);
        } else {
            if (images_->files[i].empty())
                throw std::invalid_argument("Unresolved sky image: " + images_->assets[i]);
            maps[i] = upload(textures_, images_->files[i], images_->maxDimension, images_->srgb[i]);
        }
    }
    textures_.seal();
    setLayout_ = rhi_.createDescriptorSetLayout(bindings);
    pool_ = rhi_.createDescriptorPool(
        {{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, slots}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, slots * count}},
         slots});
    const auto sets = rhi_.allocateDescriptorSets(pool_, setLayout_, slots);
    slots_.resize(slots);
    for (std::uint32_t i = 0; i < slots; ++i) {
        auto& slot = slots_[i];
        slot.set = sets.at(i);
        slot.uniform = allocator_.createBuffer(sizeof(Uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
        rhi_.writeDescriptorBuffer(
            {slot.set, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, slot.uniform.buffer, sizeof(Uniform)});
        for (std::uint32_t j = 0; j < count; ++j)
            rhi_.writeDescriptorImage({slot.set, 1 + j, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maps[j].view,
                                       maps[j].sampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    }
    layout_ = rhi_.createPipelineLayout(setLayout_, nullptr);
}
void SkyMaterialGpu::update(std::uint32_t index, const SkyMaterial* material, const SkyViewData& view,
                            float farPlane) {
    auto& slot = slots_.at(index);
    slot.active = false;
    if (!material || view.parameters[0] != 0 || view.parameters[3] != 0 || view.forward[3] != 0) return;
    if (!accepts(*material)) throw std::invalid_argument("Sky images changed without a resource reload");
    const auto value = parameters(view, *material, farPlane);
    std::memcpy(slot.uniform.mapped, &value, sizeof(value));
    allocator_.flush(slot.uniform, 0, sizeof(value));
    slot.active = true;
}
void SkyMaterialGpu::draw(rhi::ICommandRecorder& cmd, std::uint32_t index, VkPipeline pipeline) const {
    if (!pipeline || !active(index)) throw std::logic_error("Inactive sky material draw");
    cmd.bindPipeline(pipeline);
    cmd.bindDescriptorSet(layout_, slots_.at(index).set);
    cmd.draw(3);
}
} // namespace azurerender

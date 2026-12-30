#include "render/scene_passes/SceneDescriptorCapacity.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"

#include "render/IrradianceClipmapGpu.hpp"
#include "render/ResourceIndexTable.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include "render/ViewFogGpu.hpp"

#include <stdexcept>

namespace azurerender {
namespace {
using Writer = SceneDescriptorWriter;
using Backend = rhi::IRhi;
constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto depthRead = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

void storage(Backend& gpu, VkDescriptorSet set, unsigned binding, const Writer::Buffer& buffer) {
    gpu.writeDescriptorBuffer({set, binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, buffer.buffer, buffer.size});
}

void texture(Backend& gpu, VkDescriptorSet set, unsigned binding, Writer::Texture image) {
    gpu.writeDescriptorImage({set, binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, image.view, image.sampler, sampled});
}

void shadow(Backend& gpu, VkDescriptorSet set, unsigned binding, VkImageView view) {
    gpu.writeDescriptorImage({set, binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, view, VK_NULL_HANDLE, depthRead});
}

void visibility(Backend& gpu, VkDescriptorSet set, Writer::Visibility images) {
    gpu.writeDescriptorImage({set, 50, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, images.material, VK_NULL_HANDLE, sampled});
    gpu.writeDescriptorImage({set, 51, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, images.identity, VK_NULL_HANDLE, sampled});
}

void history(Backend& gpu, VkDescriptorSet set, Writer::History buffers) {
    storage(gpu, set, 45, buffers.previous);
    storage(gpu, set, 46, buffers.current);
    storage(gpu, set, 49, buffers.inputs);
}

void radiance(Backend& gpu, VkDescriptorSet set, Writer::Radiance cache) {
    if (cache.opaque) storage(gpu, set, 38, *cache.opaque);
    if (!cache.surface) return;
    const auto& surface = *cache.surface;
    static_assert(std::tuple_size_v<decltype(surface.attachments)> == SurfaceRadianceCache::kAttachments);
    for (unsigned i = 0; i < surface.attachments.size(); ++i)
        texture(gpu, set, 38 + i, surface.attachments[i]);
    if (surface.statistics) storage(gpu, set, 42, *surface.statistics);
    if (surface.selection) storage(gpu, set, 43, *surface.selection);
    // Depth 44 becomes available when the selection pass binds the scene depth.
}

template<class F> void forSlot(const Writer::Owner& owner, std::size_t slot, F write) {
    const auto range = owner.range(slot);
    for (unsigned i = 0; i < range.count; ++i) write(owner.sets()[range.first + i]);
}
} // namespace

SceneDescriptorWriter::SceneDescriptorWriter(Backend& gpu, Materials materials, bool indexed,
                                             std::uint32_t indexedReserve)
    : backend_(gpu), materials_(materials), indexedReserve_(indexedReserve) {
    const auto count = materials.entries.size();
    if (!count || (materials.projection && materials.projection->masks.size() != count))
        throw std::invalid_argument("Invalid material descriptor coverage");
    if (indexedReserve && (!indexed || indexedReserve < count || indexedReserve > kMaxIndexedMaterialReserve))
        throw std::invalid_argument("Invalid indexed material reserve");
    if (!indexed) return;
    constexpr auto shared = SceneMaterialTable::sharedSlots;
    constexpr auto block = SceneMaterialTable::materialSlots;
    if (count > (UINT32_MAX - shared) / block) throw std::overflow_error("Material texture array overflow");
    const auto slots = shared + block * static_cast<unsigned>(count);
    images_.reserve(slots);
    ResourceIndexTable<VkDescriptorImageInfo> bindings(slots);
    const auto append = [&](Texture value) {
        const VkDescriptorImageInfo info{value.sampler, value.view, sampled};
        const auto handle = bindings.insert(std::make_shared<const VkDescriptorImageInfo>(info));
        if (handle.slot != images_.size()) throw std::logic_error("Texture block slot order changed");
        images_.push_back(*bindings.acquire(handle, 0).resource);
    };
    append(materials.environment);
    append(materials.ramp);
    for (const auto& entry : materials.entries)
        for (unsigned i = 0; i < block; ++i) append(entry.slot(i));
    // Every extra descriptor must be valid even on devices without partially bound arrays.
    if (indexedReserve) {
        const auto fallback = images_.at(shared);
        images_.resize(shared + block * indexedReserve, fallback);
    }
}

void SceneDescriptorWriter::writeTextures(VkDescriptorSet set, std::size_t material) const {
    if (!images_.empty()) {
        backend_.writeDescriptorImageArray({set, 1, images_});
        return;
    }
    const auto& entry = materials_.entries.at(material);
    for (unsigned i = 0; i < 3; ++i) texture(backend_, set, 1 + i, entry.slot(i));
    texture(backend_, set, 4, materials_.environment);
    for (unsigned i = 3; i < 7; ++i) texture(backend_, set, 2 + i, entry.slot(i));
    texture(backend_, set, 11, materials_.ramp);
    texture(backend_, set, 12, entry.slot(7));
    texture(backend_, set, 25, entry.slot(8));
}

void SceneDescriptorWriter::updateEnvironment(rhi::IRhi& gpu, const Owner& owner, bool indexed,
                                              Texture current, Texture replacement) {
    const auto& sets = owner.sets();
    if (sets.empty()) throw std::logic_error("Missing environment descriptor sets");
    const auto binding = indexed ? 1U : 4U;
    std::size_t written = 0;
    try {
        // Include the attempted set in case the backend throws after writing.
        while (written < sets.size()) texture(gpu, sets[written++], binding, replacement);
    } catch (...) {
        while (written) texture(gpu, sets[--written], binding, current);
        throw;
    }
}

void SceneDescriptorWriter::writeDepthSlot(const Owner::Sets& sets, unsigned slot,
                                            Geometry geometry) const {
    const auto count = images_.empty() ? materials_.entries.size() : std::size_t{1};
    if (sets.size() % count || slot >= sets.size() / count) throw std::out_of_range("Pending descriptor slot");
    if (geometry.instanceRange > geometry.instances.size) throw std::out_of_range("Instance descriptor range");
    for (std::size_t i = 0; i < count; ++i) {
        const auto set = sets[slot * count + i];
        writeTextures(set, i);
        storage(backend_, set, 10, geometry.joints);
        storage(backend_, set, 17, geometry.vertices);
        storage(backend_, set, 21, geometry.targets);
        storage(backend_, set, 22, geometry.weights);
        backend_.writeDescriptorBuffer({set, 13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                        geometry.instances.buffer, geometry.instanceRange});
    }
}

void SceneDescriptorWriter::writeSlot(const Owner::Sets& sets, unsigned slot,
                                      Geometry geometry, Lighting lighting, Shadows shadows,
                                      Snapshot snapshot, Radiance cache) const {
    const auto count = images_.empty() ? materials_.entries.size() : std::size_t{1};
    if (cache.opaque && (cache.surface || images_.empty())) throw std::invalid_argument("Invalid radiance binding");
    writeDepthSlot(sets, slot, geometry);
    const auto fallback = materials_.entries.front().baseColor;
    for (std::size_t i = 0; i < count; ++i) {
        const auto set = sets[slot * count + i];
        backend_.writeDescriptorImage({set, 37, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       snapshot.reflectionFallback, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL});
        backend_.writeDescriptorImage({set, 52, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       snapshot.planar ? snapshot.planar : snapshot.reflectionFallback,
                                       VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL});
        texture(backend_, set, 23, lighting.probe);
        if (lighting.field) storage(backend_, set, 33, *lighting.field);
        if (lighting.clipmap) lighting.clipmap->writeTextures(set, 32);
        if (shadows.depthMap) shadow(backend_, set, 9, shadows.map.view);
        else backend_.writeDescriptorImage({set, 9, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                            shadows.map.view, VK_NULL_HANDLE, sampled});
        backend_.writeDescriptorImage({set, 28, VK_DESCRIPTOR_TYPE_SAMPLER,
                                       VK_NULL_HANDLE, shadows.map.sampler, VK_IMAGE_LAYOUT_UNDEFINED});
        if (shadows.atlas) {
            shadow(backend_, set, 29, *shadows.atlas);
            visibility(backend_, set, shadows.fallback);
        }
        storage(backend_, set, 24, lighting.irradiance);
        if (shadows.history) history(backend_, set, *shadows.history);
        radiance(backend_, set, cache);
        if (snapshot.fog) {
            snapshot.fog->writeDescriptors(set, slot, 34, 35);
            texture(backend_, set, 36, {snapshot.fogDepth, snapshot.depth.sampler});
        }
        if (const auto* projection = materials_.projection) {
            storage(backend_, set, 30, projection->records);
            if (images_.empty()) texture(backend_, set, 31, projection->masks.at(i));
            else {
                rhi::DescriptorImageArrayWrite masks{set, 31, {}};
                for (const auto& mask : projection->masks) masks.elements.push_back({mask.sampler, mask.view, sampled});
                if (indexedReserve_) {
                    const auto fallback = masks.elements.front();
                    masks.elements.resize(indexedReserve_, fallback);
                }
                backend_.writeDescriptorImageArray(masks);
            }
        }
        storage(backend_, set, 27, materials_.profiles);
        texture(backend_, set, 26, fallback);
        texture(backend_, set, 18, snapshot.depth);
        texture(backend_, set, 19, {snapshot.color, snapshot.depth.sampler});
        storage(backend_, set, 20, shadows.bounds);
        storage(backend_, set, 14, lighting.lights);
        storage(backend_, set, 15, lighting.headers);
        storage(backend_, set, 16, lighting.indices);
    }
}

void SceneDescriptorWriter::updateGeometry(Backend& gpu, const Owner& owner, std::size_t slot,
                                           const Buffer& joints, const Buffer& instances,
                                           const Buffer& weights, const Buffer* vertices) {
    forSlot(owner, slot, [&](auto set) {
        storage(gpu, set, 10, joints);
        storage(gpu, set, 13, instances);
        storage(gpu, set, 22, weights);
        if (vertices) storage(gpu, set, 17, *vertices);
    });
}

void SceneDescriptorWriter::updateHistory(Backend& gpu, const Owner& owner, std::size_t slot, History buffers) {
    forSlot(owner, slot, [&](auto set) { history(gpu, set, buffers); });
}

void SceneDescriptorWriter::updateOutline(Backend& gpu, const Owner& owner, std::size_t slot, Texture mask) {
    forSlot(owner, slot, [&](auto set) { texture(gpu, set, 26, mask); });
}

void SceneDescriptorWriter::updateVisibility(Backend& gpu, const Owner& owner, std::size_t slot,
                                             Visibility images, bool active, std::optional<bool>& bound) {
    bound.reset();
    forSlot(owner, slot, [&](auto set) { visibility(gpu, set, images); });
    bound = active;
}

void SceneDescriptorWriter::updateAtlas(Backend& gpu, const Owner& owner, std::size_t slot,
                                        VkImageView view, VkImageView& bound) {
    bound = VK_NULL_HANDLE;
    forSlot(owner, slot, [&](auto set) { shadow(gpu, set, 29, view); });
    bound = view;
}

void SceneDescriptorWriter::publishReflection(Backend& gpu, const Owner& owner, std::size_t slot,
                                              VkImageView view, VkImageLayout layout,
                                              VkDescriptorSet resolve, bool& published) {
    published = false;
    forSlot(owner, slot, [&](auto set) {
        gpu.writeDescriptorImage({set, 37, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, view, VK_NULL_HANDLE, layout});
    });
    if (resolve) gpu.writeDescriptorImage({resolve, 5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, view, VK_NULL_HANDLE, layout});
    published = true;
}
} // namespace azurerender

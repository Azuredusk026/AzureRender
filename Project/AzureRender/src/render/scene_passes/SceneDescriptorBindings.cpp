#include "render/scene_passes/SceneDescriptorCapacity.hpp"
#include "render/scene_passes/SceneDescriptorBindings.hpp"

#include "render/SurfaceRadianceCache.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
std::uint32_t checkedCount(std::uint64_t count) {
    if (count > std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("Scene descriptor count exceeds the RHI limit");
    return static_cast<std::uint32_t>(count);
}
} // namespace

SceneDescriptorLayout::Plan SceneDescriptorLayout::plan() const {
    if (!slots || !materials) throw std::invalid_argument("Scene descriptors require slots and materials");
    if (opaqueRadiance && (!bindless || surfaceRadiance))
        throw std::invalid_argument("Opaque radiance requires exclusive bindless binding 38");
    const auto materialCount = checkedCount(materials);
    if (indexedReserve && (!bindless || indexedReserve < materialCount || indexedReserve > kMaxIndexedMaterialReserve))
        throw std::invalid_argument("Invalid indexed material reserve");
    const auto capacity = indexedReserve ? indexedReserve : materialCount;
    const auto frameCount = checkedCount(slots);
    Plan result{};
    result.setsPerSlot = bindless ? 1U : materialCount;
    result.pool.maxSets = checkedCount(std::uint64_t{frameCount} * result.setsPerSlot);

    constexpr auto image = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr VkShaderStageFlags vertex = VK_SHADER_STAGE_VERTEX_BIT;
    constexpr VkShaderStageFlags fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
    const auto add = [&](std::uint32_t binding, VkDescriptorType type, std::uint32_t count = 1,
                         VkShaderStageFlags stages = VK_SHADER_STAGE_FRAGMENT_BIT) {
        result.bindings.push_back({binding, type, count, stages});
    };
    add(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, vertex | fragment);
    if (bindless) {
        const auto textures = SceneMaterialTable::sharedSlots
            + std::uint64_t{SceneMaterialTable::materialSlots} * capacity;
        add(1, image, checkedCount(textures));
    } else {
        for (unsigned binding = 1; binding <= 8; ++binding) add(binding, image);
    }
    add(9, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    add(28, VK_DESCRIPTOR_TYPE_SAMPLER);
    add(10, storage, 1, vertex);
    if (!bindless) {
        add(11, image);
        add(12, image);
    }
    add(13, storage, 1, vertex);
    for (unsigned binding : {14U, 15U, 16U}) add(binding, storage);
    add(17, storage, 1, vertex);
    add(18, image);
    add(19, image);
    add(20, storage);
    add(21, storage, 1, vertex);
    add(22, storage, 1, vertex);
    add(23, image);
    add(24, storage);
    if (!bindless) add(25, image);
    add(26, image);
    add(27, storage);
    if (probeField) add(33, storage);
    if (fog) {
        add(34, storage);
        add(35, image);
        add(36, image);
    }
    if (clipmap) add(32, image, 6);
    if (objectShadows)
        for (unsigned binding : {29U, 50U, 51U}) add(binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    if (outlineProjection) {
        add(30, storage, 1, vertex);
        add(31, image, bindless ? capacity : 1U, vertex);
    }
    add(37, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    add(52, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    if (opaqueRadiance) add(38, storage);
    if (surfaceRadiance) {
        for (unsigned i = 0; i < SurfaceRadianceCache::kAttachments; ++i) add(38 + i, image);
        if (diagnostics) add(42, storage);
        if (frameSelection) {
            add(43, storage, 1, fragment | VK_SHADER_STAGE_COMPUTE_BIT);
            add(44, image);
        }
    }
    if (shadowHistory)
        for (unsigned binding : {45U, 46U, 49U}) add(binding, storage);

    // Keep the first occurrence order of descriptor types in the pipeline layout.
    for (const auto& binding : result.bindings) {
        auto& sizes = result.pool.sizes;
        const auto found = std::find_if(sizes.begin(), sizes.end(),
            [&](const auto& size) { return size.type == binding.type; });
        const auto count = std::uint64_t{binding.count} * result.pool.maxSets;
        if (found == sizes.end()) sizes.push_back({binding.type, checkedCount(count)});
        else found->count = checkedCount(count + found->count);
    }
    return result;
}

void SceneDescriptorBindings::initialize(rhi::IRhi& backend, const SceneDescriptorLayout& spec, const Write& write) {
    if (backend_) throw std::logic_error("Scene descriptor layout already initialized");
    auto plan = spec.plan();
    backend_ = &backend;
    try {
        layout_ = backend.createDescriptorSetLayout(plan.bindings);
        if (!layout_) throw std::runtime_error("Missing scene descriptor layout");
        capacity_ = std::move(plan.pool);
        setsPerSlot_ = plan.setsPerSlot;
        materials_ = spec.materials;
        rebuild(write);
    } catch (...) {
        reset();
        throw;
    }
}

void SceneDescriptorBindings::rebuild(const Write& write) {
    if (!layout_) throw std::logic_error("Missing scene descriptor layout");
    releasePool();
    const auto pool = backend_->createDescriptorPool(capacity_);
    if (!pool) throw std::runtime_error("Missing scene descriptor pool");
    try {
        auto pending = backend_->allocateDescriptorSets(pool, layout_, capacity_.maxSets);
        if (pending.size() != capacity_.maxSets ||
            std::any_of(pending.begin(), pending.end(), [](VkDescriptorSet set) { return !set; }))
            throw std::runtime_error("Incomplete scene descriptor allocation");
        write(pending);
        sets_ = std::move(pending);
        pool_ = pool;
    } catch (...) {
        backend_->destroyDescriptorPool(pool);
        throw;
    }
}

SceneDescriptorBindings::Range SceneDescriptorBindings::range(std::size_t slot) const {
    if (sets_.empty() || slot >= sets_.size() / setsPerSlot_)
        throw std::out_of_range("Scene descriptor slot");
    return {static_cast<std::uint32_t>(slot) * setsPerSlot_, setsPerSlot_};
}

VkDescriptorSet SceneDescriptorBindings::at(std::size_t slot, std::size_t material) const {
    if (material >= materials_) throw std::out_of_range("Scene descriptor material");
    const auto frame = range(slot);
    return sets_[frame.first + (frame.count == 1 ? 0 : material)];
}

void SceneDescriptorBindings::releasePool() noexcept {
    sets_.clear();
    if (pool_) backend_->destroyDescriptorPool(pool_);
    pool_ = VK_NULL_HANDLE;
}

void SceneDescriptorBindings::reset() noexcept {
    releasePool();
    if (layout_) backend_->destroyDescriptorSetLayout(layout_);
    layout_ = VK_NULL_HANDLE;
    capacity_ = {};
    setsPerSlot_ = 0;
    materials_ = 0;
    backend_ = nullptr;
}
} // namespace azurerender

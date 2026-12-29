#include "scenes/mesh/MeshUniformBuffers.hpp"
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <type_traits>

namespace azurerender::mesh {
namespace {
enum Block : unsigned {
    kViewBlock,
    kLightingBlock,
    kFaceBlock,
    kPlanarBlock,
    kSkyBlock,
    kReferenceBlock,
    kReflectionBlock,
    kSurfaceBlock,
    kSkyDetailBlock,
    kObjectPagesBlock
};
constexpr VkDeviceSize blockRanges[]{sizeof(ViewUniforms),       sizeof(LightingUniforms),
                                     sizeof(FaceSdfUniforms),    sizeof(PlanarParameters),
                                     sizeof(SkyUniforms),        sizeof(ReferenceRasterProjectionParameters),
                                     sizeof(ReflectionUniforms), sizeof(SurfaceUniforms),
                                     sizeof(SkyDetailUniform),   sizeof(SceneReferenceObjectShadowRasterArray)};
static_assert(std::size(blockRanges) == MeshUniformBuffers::bindingCount);
constexpr auto uniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
constexpr auto both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr VkShaderStageFlags stages(unsigned index) {
    if (index == kSkyDetailBlock) return VK_SHADER_STAGE_FRAGMENT_BIT;
    if (index == kObjectPagesBlock) return VK_SHADER_STAGE_VERTEX_BIT;
    return both;
}

template <typename T> void write(rhi::IGpuAllocator& allocator, const rhi::GpuBuffer& destination, const T& value) {
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % 16 == 0);
    if (!destination.mapped || destination.size < sizeof(T))
        throw std::logic_error("Incomplete mesh uniform block");
    std::memcpy(destination.mapped, &value, sizeof(value));
    allocator.flush(destination, 0, sizeof(value));
}
} // namespace

void MeshUniformBuffers::create(rhi::IRhi& gpu, rhi::IGpuAllocator& allocator, bool referenceObjects) {
    if (backend_) throw std::logic_error("Frame descriptors already initialized");
    backend_ = &gpu;
    allocator_ = &allocator;
    referenceObjects_ = referenceObjects;
    try {
        constexpr unsigned frames = static_cast<unsigned>(kMaxFramesInFlight);
        pool_ = gpu.createDescriptorPool({{{uniform, bindingCount * frames}}, 2 * frames});
        if (!pool_) throw std::runtime_error("Missing frame descriptor pool");
        const auto group = [&](VkDescriptorSetLayout& layout, unsigned begin, unsigned count,
                               VkDescriptorSet SceneFrameSets::* field) {
            std::vector<rhi::DescriptorBindingDesc> bindings;
            for (unsigned i = 0; i < count; ++i)
                bindings.push_back({i, uniform, 1, stages(begin + i)});
            layout = gpu.createDescriptorSetLayout(bindings);
            if (!layout) throw std::runtime_error("Missing frame descriptor layout");
            const auto sets = gpu.allocateDescriptorSets(pool_, layout, frames);
            if (sets.size() != frames) throw std::runtime_error("Incomplete frame descriptor allocation");
            for (unsigned slot = 0; slot < frames; ++slot) {
                auto& frame = slots_[slot];
                const auto set = sets[slot];
                frame.sets.*field = set;
                if (!set) throw std::runtime_error("Missing frame descriptors");
                for (unsigned i = 0; i < count; ++i) {
                    const auto index = begin + i;
                    auto& target = frame.buffers[index];
                    target = allocator.createBuffer(blockRanges[index], VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
                    if (!target.buffer || !target.mapped || target.size < blockRanges[index])
                        throw std::runtime_error("Missing mapped frame uniform");
                    gpu.writeDescriptorBuffer({set, i, uniform, target.buffer, blockRanges[index]});
                }
            }
        };
        group(view_, 0, viewBindings, &SceneFrameSets::view);
        group(features_, viewBindings, featureBindings, &SceneFrameSets::features);
        // Keep a valid, disabled page table even for variants that specialize
        // out object shadows. The shadow feature only uploads live pages.
        for (auto& slot : slots_) {
            write(allocator, slot.buffers[kObjectPagesBlock], slot.previousPages);
            slot.pagesUploaded = true;
        }
    } catch (...) {
        reset();
        throw;
    }
}

void MeshUniformBuffers::reset() noexcept {
    if (!backend_) return;
    if (pool_) backend_->destroyDescriptorPool(pool_);
    if (features_) backend_->destroyDescriptorSetLayout(features_);
    if (view_) backend_->destroyDescriptorSetLayout(view_);
    for (auto& slot : slots_) {
        for (auto& buffer : slot.buffers)
            if (buffer.buffer) allocator_->destroyBuffer(buffer);
        slot = {};
    }
    pool_ = {};
    features_ = {};
    view_ = {};
    allocator_ = nullptr;
    backend_ = nullptr;
    referenceObjects_ = false;
}

void MeshUniformBuffers::upload(std::size_t slot, const FrameUniformValues& values, float seconds) {
    if (!allocator_) throw std::logic_error("Mesh uniforms are not initialized");
    auto& frame = slots_.at(slot);
    auto& last = frame.previous;
    const bool valid = frame.uploaded;
    // If flush throws, even an unchanged retry must restore all mapped data.
    frame.uploaded = false;
    const auto update = [&](Block index, auto& previous, const auto& value) {
        static_assert(std::is_same_v<decltype(previous), std::decay_t<decltype(value)>&>);
        if (valid && std::memcmp(&previous, &value, sizeof(value)) == 0) return;
        write(*allocator_, frame.buffers[index], value);
        previous = value;
    };
    auto camera = values.view;
    camera.cameraForward[3] = seconds;
    update(kViewBlock, last.view, camera);
    update(kLightingBlock, last.lighting, values.lighting);
    update(kFaceBlock, last.face, values.face);
    update(kPlanarBlock, last.planar, values.planar);
    update(kSkyBlock, last.sky, values.sky);
    update(kReferenceBlock, last.referenceCamera, values.referenceCamera);
    update(kReflectionBlock, last.ssr, values.ssr);
    update(kSurfaceBlock, last.surface, values.surface);
    update(kSkyDetailBlock, last.skyDetail, values.skyDetail);
    frame.uploaded = true;
}

void MeshUniformBuffers::uploadObjectPages(std::size_t slot, const SceneReferenceObjectShadowRasterArray& pages) {
    if (!referenceObjects_) throw std::logic_error("Object shadow raster pages were not requested");
    auto& frame = slots_.at(slot);
    if (frame.pagesUploaded && std::memcmp(&frame.previousPages, &pages, sizeof(pages)) == 0) return;
    frame.pagesUploaded = false;
    write(*allocator_, frame.buffers[kObjectPagesBlock], pages);
    frame.previousPages = pages;
    frame.pagesUploaded = true;
}
} // namespace azurerender::mesh

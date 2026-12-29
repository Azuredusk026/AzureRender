#include "render/scene_passes/SceneDescriptorBindings.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

using namespace azurerender;
namespace {
using Bindings = SceneDescriptorBindings;
static_assert(!std::is_copy_constructible_v<Bindings> && !std::is_move_assignable_v<Bindings>);

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Error, class F> void reject(F operation) {
    try { operation(); } catch (const Error&) { return; }
    throw std::runtime_error("Unexpected success");
}

const rhi::DescriptorBindingDesc& binding(const SceneDescriptorLayout::Plan& plan, unsigned id) {
    const auto& list = plan.bindings;
    const auto found = std::find_if(list.begin(), list.end(), [&](const auto& item) { return item.binding == id; });
    if (found == list.end()) throw std::runtime_error("Missing binding");
    return *found;
}

void layouts() {
    for (bool bindless : {false, true}) for (unsigned slots : {1U, 3U}) for (unsigned count : {1U, 5U}) {
        SceneDescriptorLayout spec{slots, count, bindless};
        const auto base = spec.plan();
        const unsigned sets = slots * (bindless ? 1U : count);
        const unsigned images = bindless ? 2U + 9U * count + 4U : 15U;
        require(base.pool.maxSets == sets && base.setsPerSlot == sets / slots, "Set count");
        require(base.bindings.size() == (bindless ? 20U : 30U), "Unexpected base bindings");
        require(binding(base, 1).count == (bindless ? 2U + 9U * count : 1U), "Texture array width");
        const auto checkPool = [sets](const auto& plan, unsigned textures, unsigned sampled, unsigned storage) {
            const auto& sizes = plan.pool.sizes;
            require(sizes.size() == 5, "Pool types");
            const unsigned expected[] = {textures, sampled, 1, storage, 2};
            const VkDescriptorType types[] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
            for (unsigned i = 0; i < sizes.size(); ++i)
                require(sizes[i].type == types[i] && sizes[i].count == expected[i] * sets, "Pool capacity");
        };
        checkPool(base, images, 1, 11);
        require(binding(base, 52).type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, "Planar reflection image");
        spec.diagnostics = spec.frameSelection = true;
        require(spec.plan().bindings.size() == base.bindings.size(), "Disabled radiance bindings");
        spec.objectShadows = spec.fog = spec.probeField = spec.clipmap = true;
        spec.outlineProjection = spec.shadowHistory = spec.surfaceRadiance = true;
        const auto full = spec.plan();
        const unsigned masks = bindless ? count : 1U;
        checkPool(full, images + 6 + 2 + 5 + masks, 4, 11 + 1 + 1 + 1 + 3 + 2);
        require(binding(full, 31).count == masks && binding(full, 32).count == 6, "Mask and clipmap sizes");
        require(binding(full, 43).stages == VkShaderStageFlags(VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
                "Selection visibility");
        for (unsigned id : {18U, 19U, 38U, 39U, 40U, 41U, 44U})
            require(binding(full, id).type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, "Snapshot or radiance image");
        for (unsigned id : {10U, 13U, 17U, 21U, 22U, 30U, 31U})
            require(binding(full, id).stages == VkShaderStageFlags(VK_SHADER_STAGE_VERTEX_BIT), "Vertex visibility");
        for (const auto& entry : full.bindings) {
            require(entry.binding != 0 && entry.type != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                    "Frame buffer leaked into a material set");
            require(entry.type != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC &&
                    entry.type != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, "Unexpected Vulkan dynamic offset");
            require(std::count_if(full.bindings.begin(), full.bindings.end(),
                [&](const auto& item) { return item.binding == entry.binding; }) == 1, "Overlapping bindings");
        }
        spec.opaqueRadiance = true;
        reject<std::invalid_argument>([&] { spec.plan(); });
        spec.surfaceRadiance = false;
        if (bindless) {
            const auto opaque = spec.plan();
            require(binding(opaque, 38).type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, "Opaque cache binding");
            checkPool(opaque, images + 8 + masks, 4, 18);
        } else reject<std::invalid_argument>([&] { spec.plan(); });
    }
    reject<std::invalid_argument>([] { SceneDescriptorLayout{0, 2}.plan(); });
    reject<std::invalid_argument>([] { SceneDescriptorLayout{1, 0}.plan(); });
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    reject<std::overflow_error>([] { SceneDescriptorLayout{2, max}.plan(); });
    reject<std::overflow_error>([] { SceneDescriptorLayout{1, max, true}.plan(); });
    reject<std::overflow_error>([] { SceneDescriptorLayout{1, max / 15 + 1}.plan(); });
    reject<std::overflow_error>([] { SceneDescriptorLayout{max, 1, true}.plan(); });
}

class Probe final : public rhi::IRhi {
public:
    enum class Fault { None, Layout, Pool, Allocation, Short, Empty, Write };
    Fault fault = Fault::None;
    rhi::NullRhi backend;
    std::vector<VkDescriptorPool> pools, released;
    std::vector<VkDescriptorSetLayout> layouts, destroyed;
    bool wrongOrder = false;

    VkDescriptorSetLayout createDescriptorSetLayout(const std::vector<rhi::DescriptorBindingDesc>& desc) override {
        if (fault == Fault::Layout) return VK_NULL_HANDLE;
        layouts.push_back(backend.createDescriptorSetLayout(desc));
        return layouts.back();
    }
    void destroyDescriptorSetLayout(VkDescriptorSetLayout handle) override {
        wrongOrder |= pools != released;
        destroyed.push_back(handle);
        backend.destroyDescriptorSetLayout(handle);
    }
    VkDescriptorPool createDescriptorPool(const rhi::DescriptorPoolDesc& desc) override {
        if (fault == Fault::Pool) return VK_NULL_HANDLE;
        pools.push_back(backend.createDescriptorPool(desc));
        return pools.back();
    }
    void destroyDescriptorPool(VkDescriptorPool handle) override {
        released.push_back(handle);
        backend.destroyDescriptorPool(handle);
    }
    std::vector<VkDescriptorSet> allocateDescriptorSets(VkDescriptorPool pool, VkDescriptorSetLayout layout,
                                                         unsigned count) override {
        if (fault == Fault::Allocation) throw std::runtime_error("Injected allocation failure");
        auto sets = backend.allocateDescriptorSets(pool, layout, count);
        if (fault == Fault::Short) sets.pop_back();
        if (fault == Fault::Empty) sets.back() = VK_NULL_HANDLE;
        return sets;
    }
    rhi::IGpuAllocator& allocator() override { return backend.allocator(); }
    bool supportsSampledImage(VkFormat f,bool linear)const override {return backend.supportsSampledImage(f,linear);}
    void copyBuffer(const rhi::GpuBuffer& a,const rhi::GpuBuffer& b,VkDeviceSize s)override {backend.copyBuffer(a,b,s);}
    void transitionImageLayout(const rhi::GpuImage& a,VkImageLayout b,VkImageLayout c,unsigned d)override {backend.transitionImageLayout(a,b,c,d);}
    void copyBufferToImage(const rhi::GpuBuffer& a,const rhi::GpuImage& b,unsigned w,unsigned h,unsigned l,unsigned bytes)override {backend.copyBufferToImage(a,b,w,h,l,bytes);}
    void clearImage(const rhi::GpuImage& image)override {backend.clearImage(image);}
    void generateMipmaps(const rhi::GpuImage& i,VkFormat f,unsigned w,unsigned h,unsigned l)override {backend.generateMipmaps(i,f,w,h,l);}
    VkImageView createImageView(VkImage i,VkFormat f,VkImageAspectFlags a,unsigned l,unsigned b=0,VkImageViewType t=VK_IMAGE_VIEW_TYPE_2D,unsigned layers=1)override {return backend.createImageView(i,f,a,l,b,t,layers);}
    void destroyImageView(VkImageView value)override {backend.destroyImageView(value);}
    VkSampler createSampler(const rhi::SamplerDesc& desc)override {return backend.createSampler(desc);}
    void destroySampler(VkSampler value)override {backend.destroySampler(value);}
    void executeOneShot(const std::function<void(rhi::ICommandRecorder&)>& record)override {backend.executeOneShot(record);}
#define UNUSED_RHI_RESULT(type,name,args) type name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
#define UNUSED_RHI_VOID(name,args) void name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
    UNUSED_RHI_RESULT(VkShaderModule,createShaderModule,(const std::vector<char>&))
    UNUSED_RHI_VOID(destroyShaderModule,(VkShaderModule))
    UNUSED_RHI_RESULT(VkPipelineLayout,createPipelineLayout,(VkDescriptorSetLayout,const rhi::PushConstantRangeDesc*))
    UNUSED_RHI_VOID(destroyPipelineLayout,(VkPipelineLayout))
    UNUSED_RHI_RESULT(VkPipeline,createGraphicsPipeline,(const rhi::GraphicsPipelineDesc&))
    UNUSED_RHI_VOID(destroyPipeline,(VkPipeline))
    UNUSED_RHI_RESULT(VkPipeline,createComputePipeline,(const rhi::ComputePipelineDesc&))
    UNUSED_RHI_VOID(writeDescriptorImage,(const rhi::DescriptorImageWrite&))
    UNUSED_RHI_VOID(writeDescriptorImageArray,(const rhi::DescriptorImageArrayWrite&))
    UNUSED_RHI_VOID(writeDescriptorBuffer,(const rhi::DescriptorBufferWrite&))
    UNUSED_RHI_RESULT(VkRenderPass,createRenderPass,(const rhi::RenderPassDesc&))
    UNUSED_RHI_VOID(destroyRenderPass,(VkRenderPass))
    UNUSED_RHI_RESULT(VkFramebuffer,createFramebuffer,(const rhi::FramebufferDesc&))
    UNUSED_RHI_VOID(destroyFramebuffer,(VkFramebuffer))
#undef UNUSED_RHI_RESULT
#undef UNUSED_RHI_VOID
};

void lifetime(bool bindless, unsigned slots, unsigned count) {
    using Fault = Probe::Fault;
    Probe probe;
    {
        Bindings owner;
        SceneDescriptorLayout spec{slots, count, bindless};
        unsigned writes = 0;
        const auto write = [&](const Bindings::Sets& pending) {
            require(owner.sets().empty(), "Premature set publication");
            require(pending.size() == slots * (bindless ? 1U : count), "Pending set range");
            if (probe.fault == Fault::Write) throw std::runtime_error("Injected resource write failure");
            ++writes;
        };
        reject<std::logic_error>([&] { owner.rebuild(write); });
        for (auto fault : {Fault::Layout, Fault::Pool, Fault::Allocation, Fault::Short, Fault::Empty, Fault::Write}) {
            probe.fault = fault;
            reject<std::runtime_error>([&] { owner.initialize(probe, spec, write); });
            require(!owner.layout() && owner.sets().empty() && !writes, "Failure state");
            require(probe.pools == probe.released && probe.layouts == probe.destroyed, "Initial rollback");
        }
        probe.fault = Fault::None;
        owner.initialize(probe, spec, write);
        const auto layout = owner.layout();
        const auto first = owner.sets().front();
        reject<std::logic_error>([&] { owner.initialize(probe, spec, write); });
        for (unsigned frame = 0; frame < slots; ++frame) {
            const auto span = owner.range(frame);
            const auto stride = bindless ? 1U : count;
            require(span.first == frame * stride && span.count == stride, "Frame offset");
            for (unsigned i = 0; i < count; ++i)
                require(owner.at(frame, i) == owner.sets().at(frame * stride + (bindless ? 0U : i)), "Material offset");
        }
        reject<std::out_of_range>([&] { owner.at(slots, 0); });
        reject<std::out_of_range>([&] { owner.at(0, count); });
        for (auto fault : {Fault::Pool, Fault::Allocation, Fault::Short, Fault::Empty, Fault::Write}) {
            probe.fault = fault;
            reject<std::runtime_error>([&] { owner.rebuild(write); });
            require(owner.layout() == layout && owner.sets().empty() && probe.pools == probe.released,
                    "Rebuild retained stale sets or leaked pool");
            reject<std::out_of_range>([&] { owner.range(0); });
            probe.fault = Fault::None;
            owner.rebuild(write);
            require(owner.layout() == layout && owner.at(0, 0) != first, "Layout reuse or set refresh");
        }
        owner.reset();
        owner.reset();
        require(!owner.layout() && owner.sets().empty() && writes == 6, "Repeated teardown");
        owner.initialize(probe, spec, write);
    }
    require(!probe.wrongOrder && probe.layouts == probe.destroyed && probe.pools == probe.released, "Teardown order");
}
} // namespace

int main() try {
    layouts();
    for (bool bindless : {false, true}) for (unsigned slots : {1U, 3U}) for (unsigned count : {1U, 5U})
        lifetime(bindless, slots, count);
    std::cout << "Scene descriptors: 8 layouts, offsets, 48 initial and 40 rebuild failures passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

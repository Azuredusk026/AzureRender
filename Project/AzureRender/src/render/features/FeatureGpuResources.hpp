#pragma once

#include "render/RenderGraph.hpp"
#include "resources/BinaryFile.hpp"

#include <array>
#include <map>
#include <memory>

namespace azurerender {
struct FeatureImageBinding {
    RenderGraph::ResourceId resource;
    VkImageView view;
    VkExtent3D extent;
};

class FeatureTexture final {
public:
    FeatureTexture(rhi::IRhi& backend, VkImageViewType type, VkExtent3D extent, VkFormat format,
                   unsigned layers = 1, unsigned mipLevels = 1)
        : backend_(backend), extent_(extent), layers_(layers) {
        constexpr auto usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        auto& allocator = backend_.allocator();
        if (type == VK_IMAGE_VIEW_TYPE_3D) image_ = allocator.createImage3D(extent, format, usage, mipLevels);
        else if (type == VK_IMAGE_VIEW_TYPE_2D_ARRAY) image_ = allocator.createImage2DArray({extent.width, extent.height}, layers, format, usage, mipLevels);
        else image_ = allocator.createImage2D(extent.width, extent.height, format, usage, mipLevels);
        try {
            auto makeView=[&](unsigned base,unsigned count) {
                return backend_.createImageView(image_.image,format,VK_IMAGE_ASPECT_COLOR_BIT,count,base,type,layers);
            };
            view_ = makeView(0,mipLevels);
            if(mipLevels>1){
                mipViews_.reserve(mipLevels);
                for(unsigned level=0;level<mipLevels;++level) mipViews_.push_back(makeView(level,1));
            }
            backend_.executeOneShot([&](auto& commands) {
                auto barrier = state();
                barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                barrier.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
                barrier.srcAccessMask = 0;
                commands.imageBarrier(barrier);
            });
        } catch (...) { release(); throw; }
    }
    FeatureTexture(const FeatureTexture&) = delete;
    FeatureTexture& operator=(const FeatureTexture&) = delete;
    ~FeatureTexture() { release(); }

    FeatureImageBinding import(RenderGraph& graph, const char* name) const {
        return {graph.importImage(name, state(), view_, true), view_, extent_};
    }
    VkImageView view() const { return view_; }
    VkImageView mipView(unsigned level) const {
        if(level==0 && mipViews_.empty()) return view_;
        return mipViews_.at(level);
    }
    unsigned mipLevels() const { return image_.mipLevels; }
    VkImage image() const { return image_.image; }
private:
    rhi::ImageBarrierDesc state() const {
        rhi::ImageBarrierDesc barrier{};
        barrier.image = image_.image;
        barrier.oldLayout = barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.layerCount = layers_;
        barrier.mipLevels = image_.mipLevels;
        barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        return barrier;
    }
    void release() noexcept {
        for(auto view:mipViews_) backend_.destroyImageView(view);
        if (view_) backend_.destroyImageView(view_);
        backend_.allocator().destroyImage(image_);
    }
    rhi::IRhi& backend_;
    VkExtent3D extent_;
    unsigned layers_;
    rhi::GpuImage image_{};
    VkImageView view_{};
    std::vector<VkImageView> mipViews_;
};

class FeatureBuffer final {
public:
    FeatureBuffer(rhi::IGpuAllocator& allocator, VkDeviceSize bytes, bool host)
        : allocator_(allocator), value_(allocator.createBuffer(bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,host)) {}
    FeatureBuffer(const FeatureBuffer&) = delete;
    ~FeatureBuffer() { allocator_.destroyBuffer(value_); }
    const rhi::GpuBuffer& value() const { return value_; }
    RenderGraph::ResourceId import(RenderGraph& graph,const char* name,bool host = false) const {
        rhi::BufferBarrierDesc initial{value_.buffer,0,value_.size};
        initial.dstStageMask = host ? VK_PIPELINE_STAGE_HOST_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        initial.dstAccessMask = host ? VK_ACCESS_HOST_WRITE_BIT : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        return graph.importBuffer(name,initial);
    }
private:
    rhi::IGpuAllocator& allocator_;
    rhi::GpuBuffer value_;
};

class FeatureSampler final {
public:
    FeatureSampler(rhi::IRhi& backend, VkFilter filter, bool repeat = false,
                   bool mipmapLinear = false, float maxAnisotropy = 1.F) : backend_(backend) {
        rhi::SamplerDesc desc;
        desc.filter = filter;
        desc.mipmapLinear = mipmapLinear;
        desc.maxLod = mipmapLinear ? VK_LOD_CLAMP_NONE : 0.F;
        desc.maxAnisotropy = maxAnisotropy;
        desc.addressU = desc.addressV = desc.addressW = repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_ = backend_.createSampler(desc);
    }
    FeatureSampler(const FeatureSampler&) = delete;
    ~FeatureSampler() { backend_.destroySampler(sampler_); }
    VkSampler get() const { return sampler_; }
private:
    rhi::IRhi& backend_;
    VkSampler sampler_;
};

class FeatureBindings final {
public:
    FeatureBindings(rhi::IRhi& backend, std::vector<rhi::DescriptorBindingDesc> bindings,
                    unsigned count, rhi::PushConstantRangeDesc push)
        : backend_(backend) {
        try {
            setLayout_ = backend_.createDescriptorSetLayout(bindings);
            std::map<VkDescriptorType, unsigned> totals;
            for (const auto& binding : bindings) totals[binding.type] += binding.count * count;
            rhi::DescriptorPoolDesc desc;
            desc.maxSets = count;
            for (const auto& [type, total] : totals) desc.sizes.push_back({type, total});
            pool_ = backend_.createDescriptorPool(desc);
            sets_ = backend_.allocateDescriptorSets(pool_, setLayout_, count);
            layout_ = backend_.createPipelineLayout(setLayout_, push.size ? &push : nullptr);
        } catch (...) { release(); throw; }
    }
    FeatureBindings(const FeatureBindings&) = delete;
    FeatureBindings& operator=(const FeatureBindings&) = delete;
    ~FeatureBindings() { release(); }
    VkPipelineLayout layout() const { return layout_; }
    VkDescriptorSet set(unsigned slot) const { return sets_.at(slot); }
    void buffer(unsigned slot, unsigned index, const rhi::GpuBuffer& buffer) {
        backend_.writeDescriptorBuffer({set(slot), index, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, buffer.buffer, buffer.size});
    }
    void image(unsigned slot, unsigned index, VkImageView view, VkSampler sampler = VK_NULL_HANDLE,
               VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL) {
        backend_.writeDescriptorImage({set(slot), index, sampler ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                  : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, view, sampler, layout});
    }
private:
    void release() noexcept {
        if (layout_) backend_.destroyPipelineLayout(layout_);
        if (pool_) backend_.destroyDescriptorPool(pool_);
        if (setLayout_) backend_.destroyDescriptorSetLayout(setLayout_);
    }
    rhi::IRhi& backend_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool pool_{};
    VkPipelineLayout layout_{};
    std::vector<VkDescriptorSet> sets_;
};

class FeatureComputeKernel final {
public:
    FeatureComputeKernel(rhi::IRhi& backend, const std::string& path, VkPipelineLayout layout, unsigned variants)
        : backend_(backend), layout_(layout) {
        pipelines_.reserve(variants);
        auto shader = backend_.createShaderModule(readBinaryFile(path));
        try {
            for (unsigned i = 0; i < variants; ++i)
                pipelines_.push_back(backend_.createComputePipeline({shader, layout, {{0, i}}}));
        } catch (...) {
            backend_.destroyShaderModule(shader);
            release();
            throw;
        }
        backend_.destroyShaderModule(shader);
    }
    FeatureComputeKernel(const FeatureComputeKernel&) = delete;
    FeatureComputeKernel& operator=(const FeatureComputeKernel&) = delete;
    ~FeatureComputeKernel() { release(); }
    template<class Push>
    void dispatch(rhi::ICommandRecorder& commands, unsigned variant, VkDescriptorSet set, const Push& push,
                  unsigned x, unsigned y, unsigned z = 1) const {
        commands.bindComputePipeline(pipelines_.at(variant));
        commands.bindComputeDescriptorSet(layout_, set);
        commands.pushConstants(layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, &push, sizeof(push));
        commands.dispatch(x,y,z);
    }
    void dispatchNoPush(rhi::ICommandRecorder& commands, unsigned variant, VkDescriptorSet set,
                        unsigned x, unsigned y, unsigned z = 1) const {
        commands.bindComputePipeline(pipelines_.at(variant));
        commands.bindComputeDescriptorSet(layout_, set);
        commands.dispatch(x,y,z);
    }
private:
    void release() noexcept { for (auto pipeline : pipelines_) backend_.destroyPipeline(pipeline); }
    rhi::IRhi& backend_;
    VkPipelineLayout layout_;
    std::vector<VkPipeline> pipelines_;
};
} // namespace azurerender

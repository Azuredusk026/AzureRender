#pragma once

#include "render/RenderGraph.hpp"
#include "resources/BinaryFile.hpp"

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

namespace azurerender {
// A native handle may be recycled as soon as the resource is retired.
// Allocate identities at construction, never in the per-frame binding path.
inline std::uint64_t newFeatureLifetime() noexcept {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

struct FeatureImageBinding {
    RenderGraph::ResourceId resource;
    VkImageView view;
    VkExtent3D extent;
    std::uint64_t lifetime{};
};

struct FeatureTextureScope {
    VkPipelineStageFlags stages;
    VkAccessFlags access;

    constexpr FeatureTextureScope operator|(FeatureTextureScope other) const noexcept {
        return {stages | other.stages, access | other.access};
    }
};

namespace textureUse {
inline constexpr FeatureTextureScope computeRead{VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT};
inline constexpr FeatureTextureScope computeWrite{VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT};
inline constexpr FeatureTextureScope vertexRead{VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT};
inline constexpr FeatureTextureScope fragmentRead{VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT};
inline constexpr FeatureTextureScope copySource{VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT};
inline constexpr FeatureTextureScope copyDestination{VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
inline constexpr FeatureTextureScope colorWrite{VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
inline constexpr FeatureTextureScope colorLoad{VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                               VK_ACCESS_COLOR_ATTACHMENT_READ_BIT};
} // namespace textureUse

// first covers all possible users immediately after the initial transition.
// A graph declaration can be abandoned. Import the union of possible preceding
// uses without advancing a per-frame cursor. The graph supplies the next use.
struct FeatureTextureUsage {
    FeatureTextureScope first = textureUse::computeWrite;
    FeatureTextureScope subsequent = textureUse::computeRead;
    constexpr FeatureTextureScope preceding() const noexcept { return first | subsequent; }
};

class FeatureTexture final {
    friend class FeatureTextureBatch;
    FeatureTexture(rhi::IRhi& backend, VkImageViewType type, VkExtent3D extent, VkFormat format,
                   unsigned layers, unsigned mipLevels, FeatureTextureScope preceding)
        : backend_(backend), extent_(extent), layers_(layers), preceding_(preceding) {
        VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (preceding.access & VK_ACCESS_TRANSFER_WRITE_BIT) usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (preceding.access & (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT))
            usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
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
        } catch (...) { release(); throw; }
    }
public:
    FeatureTexture(const FeatureTexture&) = delete;
    bool matches(VkExtent3D size) const noexcept {
        return extent_.width == size.width && extent_.height == size.height && extent_.depth == size.depth;
    }
    FeatureTexture& operator=(const FeatureTexture&) = delete;
    ~FeatureTexture() { release(); }

    FeatureImageBinding import(RenderGraph& graph, const char* name) const {
        return {graph.importImage(name, state(preceding_), view_, true), view_, extent_, lifetime_};
    }
    FeatureImageBinding binding() const { return {0, view_, extent_, lifetime_}; }
    FeatureImageBinding baseMip() const {
        return {0, mipView(0), extent_, lifetime_};
    }
    VkImageView view() const { return view_; }
    VkImageView mipView(unsigned level) const {
        if(level==0 && mipViews_.empty()) return view_;
        return mipViews_.at(level);
    }
    unsigned mipLevels() const { return image_.mipLevels; }
    VkImage image() const { return image_.image; }
private:
    rhi::ImageBarrierDesc state(FeatureTextureScope scope) const {
        rhi::ImageBarrierDesc barrier{};
        barrier.image = image_.image;
        barrier.oldLayout = barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.layerCount = layers_;
        barrier.mipLevels = image_.mipLevels;
        barrier.srcStageMask = barrier.dstStageMask = scope.stages;
        barrier.srcAccessMask = barrier.dstAccessMask = scope.access;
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
    FeatureTextureScope preceding_;
    const std::uint64_t lifetime_ = newFeatureLifetime();
    rhi::GpuImage image_{};
    VkImageView view_{};
    std::vector<VkImageView> mipViews_;
};

// Destinations stay valid through commit. The caller retires all users of
// the old textures before replacing a group. Only fresh images enter the
// submission owner, so pending work never borrows a feature or stack slot.
class FeatureTextureBatch final {
    using Texture = std::unique_ptr<FeatureTexture>;
    struct Request {
        Texture* target;
        VkImageViewType type;
        VkExtent3D extent;
        VkFormat format;
        unsigned layers;
        unsigned levels;
        FeatureTextureUsage usage;
    };

public:
    explicit FeatureTextureBatch(rhi::IRhi& backend) : backend_(backend) {}
    FeatureTextureBatch(const FeatureTextureBatch&) = delete;
    FeatureTextureBatch& operator=(const FeatureTextureBatch&) = delete;

    void add(Texture& target, VkImageViewType type, VkExtent3D size, VkFormat format,
             unsigned layers = 1, unsigned levels = 1, FeatureTextureUsage usage = {}) {
        if (!size.width || !size.height || !size.depth || !layers || !levels)
            throw std::invalid_argument("Empty feature texture range");
        if (!usage.first.stages || !usage.first.access)
            throw std::invalid_argument("Missing initial feature texture usage");
        for (const auto& request : requests_) {
            if (request.target == &target)
                throw std::invalid_argument("Duplicate feature texture destination");
        }
        requests_.push_back({&target, type, size, format, layers, levels, usage});
    }

    void commit() {
        if (requests_.empty()) return;
        std::vector<Request> requests;
        requests.swap(requests_);
        auto staged = std::make_shared<std::vector<Texture>>();
        staged->reserve(requests.size());
        std::vector<rhi::ImageBarrierDesc> barriers;
        barriers.reserve(requests.size());
        for (const auto& request : requests) {
            Texture texture(new FeatureTexture(backend_, request.type, request.extent,
                                               request.format, request.layers, request.levels,
                                               request.usage.preceding()));
            auto barrier = texture->state(request.usage.first);
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            barrier.srcAccessMask = 0;
            barriers.push_back(barrier);
            staged->push_back(std::move(texture));
        }

        backend_.executeOwnedOneShot(staged, [&](auto& commands) {
            commands.imageBarriers(barriers.data(), barriers.size());
        });
        // Swaps cannot throw. Release the retired group after all slots change.
        for (std::size_t i = 0; i < requests.size(); ++i)
            requests[i].target->swap((*staged)[i]);
    }

private:
    rhi::IRhi& backend_;
    std::vector<Request> requests_;
};


class FeatureBuffer final {
public:
    FeatureBuffer(rhi::IGpuAllocator& allocator, VkDeviceSize bytes, bool host,
                  VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
        : allocator_(allocator), value_(allocator.createBuffer(bytes, usage, host)) {}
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
    std::uint64_t lifetime() const noexcept { return lifetime_; }
private:
    rhi::IRhi& backend_;
    VkSampler sampler_;
    const std::uint64_t lifetime_ = newFeatureLifetime();
};

class FeatureBindings final {
public:
    FeatureBindings(rhi::IRhi& backend, std::vector<rhi::DescriptorBindingDesc> bindings,
                    unsigned count, rhi::PushConstantRangeDesc push)
        : backend_(backend) {
        try {
            stride_ = bindings.size();
            if (count && stride_ > tags_.max_size() / count)
                throw std::length_error("Feature descriptor table is too large");
            tags_.resize(stride_ * count);
            setLayout_ = backend_.createDescriptorSetLayout(bindings);
            std::map<VkDescriptorType, unsigned> totals;
            for (const auto& binding : bindings) totals[binding.type] += binding.count * count;
            rhi::DescriptorPoolDesc desc;
            desc.maxSets = count;
            for (const auto& [type, total] : totals) desc.sizes.push_back({type, total});
            pool_ = backend_.createDescriptorPool(desc);
            sets_ = backend_.allocateDescriptorSets(pool_, setLayout_, count);
            if (sets_.size() != count) throw std::runtime_error("Incomplete feature descriptor allocation");
            layout_ = backend_.createPipelineLayout(setLayout_, push.size ? &push : nullptr);
        } catch (...) { release(); throw; }
    }
    FeatureBindings(const FeatureBindings&) = delete;
    FeatureBindings& operator=(const FeatureBindings&) = delete;
    ~FeatureBindings() { release(); }
    VkPipelineLayout layout() const { return layout_; }
    VkDescriptorSet set(unsigned slot) const { return sets_.at(slot); }
    // The host retires currentFrame before declaration. A cache entry describes
    // the descriptor already written to this set, even if recording is abandoned.
    void buffer(unsigned slot, unsigned index, const rhi::GpuBuffer& value, std::uint64_t lifetime = 0) {
        const auto descriptor = set(slot);
        auto* tag = entry(slot, index);
        if (tag && lifetime && tag->resource == lifetime && tag->buffer == value.buffer &&
            tag->range == value.size) return;
        if (tag) *tag = {};
        backend_.writeDescriptorBuffer({descriptor, index, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                        value.buffer, value.size});
        if (tag) {
            tag->buffer = value.buffer;
            tag->range = value.size;
            tag->resource = lifetime;
        }
    }

    // Bare handles have no lifetime guarantee. These writes are unconditional.
    void image(unsigned slot, unsigned index, VkImageView view, VkSampler sampler = VK_NULL_HANDLE,
               VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL) {
        writeImage(slot, index, view, sampler, layout, 0, 0);
    }

    void storage(unsigned slot, unsigned index, const FeatureImageBinding& image) {
        writeImage(slot, index, image.view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL, image.lifetime, 0);
    }

    void sampled(unsigned slot, unsigned index, const FeatureImageBinding& image,
                 const FeatureSampler& sampler, VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        writeImage(slot, index, image.view, sampler.get(), layout, image.lifetime, sampler.lifetime());
    }

    // Scene views share the framebuffer generation. Compare both native handles
    // within a generation and invalidate borrowed views on every resize.
    void screen(unsigned slot, unsigned index, const RenderGraph& graph, RenderGraph::ResourceId id,
                const FeatureSampler& sampler, VkImageLayout layout) {
        writeImage(slot, index, graph.imageView(id), sampler.get(), layout, targets_, sampler.lifetime(),
                   graph.image(id));
    }
    void invalidateTargets() noexcept { targets_ = newFeatureLifetime(); }

private:
    struct Binding {
        std::uint64_t resource{}, sampling{};
        VkImageView view{};
        VkSampler sampler{};
        VkImageLayout layout{};
        VkImage target{};
        VkBuffer buffer{};
        VkDeviceSize range{};
    };

    Binding* entry(unsigned slot, unsigned index) noexcept {
        // Sparse layouts outside the compact prefix still use ordinary writes.
        return index < stride_ ? &tags_[slot * stride_ + index] : nullptr;
    }

    void writeImage(unsigned slot, unsigned index, VkImageView view, VkSampler sampler, VkImageLayout layout,
                    std::uint64_t resource, std::uint64_t sampling, VkImage target = VK_NULL_HANDLE) {
        const auto descriptor = set(slot);
        auto* tag = entry(slot, index);
        if (tag && resource && tag->resource == resource && tag->sampling == sampling &&
            tag->view == view && tag->sampler == sampler && tag->layout == layout && tag->target == target)
            return;
        // A backend error can occur after a partial write. Force a retry even
        // when the caller requests the value that preceded the failed update.
        if (tag) *tag = {};
        const auto type = sampler ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        backend_.writeDescriptorImage({descriptor, index, type, view, sampler, layout});
        if (tag) *tag = {resource, sampling, view, sampler, layout, target};
    }
    std::size_t stride_{};
    std::vector<Binding> tags_;
    std::uint64_t targets_ = newFeatureLifetime();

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

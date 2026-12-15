#pragma once
#include "assets/GltfLoader.hpp"
#include "render/DepthPrepassSplit.hpp"
#include "render/GpuConservativeOcclusion.hpp"
#include "scene/RenderBatching.hpp"
#include <utility>
#include <stdexcept>
#include <optional>
#include <string>
namespace azurerender {
class SceneOcclusionPass final {
  public:
    struct Setup {
        unsigned slots;
        VkExtent2D extent;
        std::shared_ptr<const rhi::RenderPassDesc> description;
        VkFormat format;
        bool compute, culling, depth;
        VkSampleCountFlagBits samples;
    };
    struct Pose {
        const AssetPose& pose;
        std::array<float, 2> morph;
    };
    using Span = std::array<std::uint32_t, 3>;
    // Mesh and pose lookups are synchronous. All inputs expire after prepare.
    template <class Result> class Lookup {
        const void* fn_;
        Result (*invoke_)(const void*, std::size_t);

      public:
        template <class F>
        explicit Lookup(const F& fn)
            : fn_(&fn), invoke_([](const void* object, std::size_t index) -> Result {
                  return (*static_cast<const F*>(object))(index);
              }) {}
        Result operator()(std::size_t index) const { return invoke_(fn_, index); }
    };
    struct Candidates {
        const std::vector<scene::SceneInstance>& instances;
        const std::vector<const scene::SceneInstance*>& visible;
        const std::vector<Span>& spans;
        const std::vector<std::shared_ptr<const AssetPose>>& bindPoses;
        const std::vector<std::array<float, 16>>& clip;
        std::size_t meshCount;
        Lookup<const LoadedAsset&> mesh;
        Lookup<Pose> pose;
        bool platform;
    };
    struct Attachments {
        const rhi::RenderPassDesc* description;
        VkFramebuffer framebuffer;
        VkImage depth;
        VkImageView view;
        std::array<VkImage, 3> colors;
        VkExtent2D extent;
        VkSampleCountFlagBits samples;
        bool enabled, singlePass;
    };
    struct Recording {
        const SceneOcclusionPass* owner;
        std::size_t slot;
        std::uint64_t generation;
    };
    struct Output {
        const rhi::GpuBuffer* buffer;
        std::uint32_t capacity, count;
    };
    struct Mapping {
        std::vector<std::size_t> offsets;
        std::vector<std::uint32_t> slots;
    };
    SceneOcclusionPass() = default;
    SceneOcclusionPass(const SceneOcclusionPass&) = delete;
    SceneOcclusionPass& operator=(const SceneOcclusionPass&) = delete;
    ~SceneOcclusionPass() { reset(); }
    void configure(rhi::IRhi&, rhi::IGpuAllocator&, const Setup&);
    void reset() noexcept;
    void prepare(std::size_t, bool allowed, const std::string& shaders, const Candidates&);
    bool prepared(std::size_t slot) const noexcept {
        return slot < frames_.size() && frames_[slot].ticket.has_value();
    }
    bool active(std::size_t, const Attachments&) const;
    Output output(std::size_t) const;
    Mapping takeMapping(std::size_t);
    bool recorded(std::size_t slot) const noexcept { return slot < frames_.size() && frames_[slot].resumed; }
    std::uint32_t lastZeroCommands(std::size_t slot) const noexcept {
        return slot < frames_.size() ? frames_[slot].lastZeroCommands : 0;
    }
    const std::string& fallback() const noexcept { return fallback_; }
    VkRenderPass colorPass() const {
        if (!split_) throw std::logic_error("Missing depth split");
        return split_->colorPass();
    }
    rhi::RenderPassBeginDesc depthPass(rhi::RenderPassBeginDesc) const;
    // The caller retires the slot before preparing it again or releasing the pass.
    Recording bind(std::size_t);
    const rhi::GpuBuffer& source(const Recording&) const;
    void hierarchy(rhi::ICommandRecorder&, const Recording&, VkImageView);
    void cull(rhi::ICommandRecorder&, const Recording&);
    void resume(rhi::ICommandRecorder&, const Recording&, VkImage, const std::array<VkImage, 3>&);
    void recordAfterDepth(rhi::ICommandRecorder&, const Recording&, const Attachments&);

  private:
    struct Frame {
        std::unique_ptr<GpuConservativeOcclusion> commands;
        std::unique_ptr<DepthPyramidGpu> pyramid;
        rhi::GpuBuffer source{};
        std::optional<GpuConservativeOcclusion::Ticket> ticket;
        std::uint32_t capacity = 0, lastZeroCommands = 0;
        std::string failure;
        std::uint64_t generation = 0;
        Mapping mapping;
        bool bound = false, reduced = false, consumed = false, resumed = false;
    };
    void reduceImpl(rhi::ICommandRecorder&, const Recording&, VkImageView);
    void cullImpl(rhi::ICommandRecorder&, const Recording&);
    void resumeImpl(rhi::ICommandRecorder&, const Recording&, VkImage, const std::array<VkImage, 3>&);
    const Frame& checked(const Recording&) const;
    std::vector<Frame> frames_;
    std::vector<bool> meshes_;
    std::shared_ptr<const rhi::RenderPassDesc> description_;
    std::unique_ptr<DepthPrepassSplit> split_;
    VkExtent2D extent_{};
    rhi::IRhi* backend_ = nullptr;
    rhi::IGpuAllocator* allocator_ = nullptr;
    bool allowed_ = false, busy_ = false;
    std::uint64_t generation_ = 0;
    std::string fallback_;
};
} // namespace azurerender

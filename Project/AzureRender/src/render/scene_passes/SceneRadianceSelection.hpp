#pragma once
#include "render/scene_passes/SceneFrameSets.hpp"

#include "render/GpuPredicateDrawSelection.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/ScreenSpaceReflection.hpp"

#include <optional>
#include <string>
#include <vector>

namespace azurerender {
class SurfaceRadianceCache;

// Each retired frame slot can be prepared again independently. The caller
// keeps the source commands, cache, pipelines and descriptor sets alive.
class SceneRadianceSelection final {
public:
    struct Indirect {
        VkBuffer buffer{};
        VkDeviceSize size{}, fastOffset{};
    };
    struct Recording {
        std::size_t slot;
        std::uint64_t generation;
        const SceneRadianceSelection* owner;
        VkImage sourceDepth;
        VkPipelineLayout layout;
        VkPipeline copy, commit;
        VkDescriptorSet set;
        SceneFrameSets frame;
    };
    SceneRadianceSelection() = default;
    SceneRadianceSelection(const SceneRadianceSelection&) = delete;
    SceneRadianceSelection& operator=(const SceneRadianceSelection&) = delete;
    ~SceneRadianceSelection() { reset(); }

    void initialize(rhi::IRhi&, rhi::IGpuAllocator&, SurfaceRadianceCache&, unsigned slots,
                    VkExtent2D, VkFormat, const rhi::RenderPassDesc*, const std::string& shaderDirectory);
    void reset() noexcept;
    static bool accepts(const AssetMaterial& material) noexcept {
        return ordinaryOpaqueMaterial(material) && !extendedMaterialLighting(material) &&
            !material.coverageTexture.present && !material.nprDiffuse.screenLightingNormal &&
            !opaqueSurfaceOverlay(material);
    }
    VkRenderPass validationPass() const noexcept { return validation_; }
    VkRenderPass copyPass() const noexcept { return copy_; }
    const std::string& fallback() const noexcept { return fallback_; }
    bool enabled() const noexcept { return cache_ != nullptr; }
    void prepare(std::size_t slot, const rhi::GpuBuffer* source, std::uint32_t capacity,
                 std::uint32_t count, const ScreenSpaceReflectionSettings&, bool lighting,
                 std::uint32_t isolation, std::uint32_t effect);
    const Indirect* indirect(std::size_t slot) const {
        if (!enabled()) return nullptr;
        const auto& frame = frames_.at(slot);
        return frame.ticket ? &frame.output : nullptr;
    }
    bool active(std::size_t slot, bool depthSplit) const { return depthSplit && indirect(slot); }

    // A replacement pool may reuse both the depth view and native set handles.
    void invalidateBindings() noexcept {
        for (auto& frame : frames_) {
            frame.boundDepth = VK_NULL_HANDLE;
            frame.ticket.reset();
        }
    }
    Recording bind(std::size_t slot, VkImage depth, VkImageView view, VkPipelineLayout layout,
                   VkPipeline copy, VkPipeline commit, const std::vector<VkDescriptorSet>&,
                   std::size_t setsPerSlot, SceneFrameSets);
    VkImage validationDepth(std::size_t slot) const { return frames_.at(slot).depth.image; }
    rhi::RenderPassBeginDesc validationDescription(const Recording&) const;
    void recordDepthCopy(rhi::ICommandRecorder&, const Recording&) const;
    void record(rhi::ICommandRecorder&, const Recording&);

private:
    struct Frame {
        std::unique_ptr<GpuPredicateDrawSelection> selector;
        std::optional<GpuPredicateDrawSelection::Ticket> ticket;
        rhi::GpuImage depth{};
        VkFramebuffer framebuffer{};
        VkImageView view{}, boundDepth{};
        VkBuffer source{};
        VkDeviceSize sourceSize{};
        Indirect output{};
        std::uint64_t generation{};
        bool recorded{};
    };
    const Frame& checked(const Recording&) const;
    std::vector<Frame> frames_;
    rhi::IRhi* backend_{};
    rhi::IGpuAllocator* allocator_{};
    SurfaceRadianceCache* cache_{};
    VkRenderPass validation_{}, copy_{};
    VkExtent2D extent_{};
    std::string shaderPath_, fallback_;
    std::uint64_t generation_{};
};
} // namespace azurerender

#pragma once
#include "render/scene_passes/ScenePipelineResources.hpp"
#include "render/MaterialUvGradients.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "render/SceneReferenceDepthTargets.hpp"
#include "render/ScreenObjectVisibility.hpp"
#include "render/CameraViewDescriptor.hpp"
#include "scene/RenderBatching.hpp"
#include <memory>
#include <optional>
namespace azurerender {
class SceneMaterialSampling;
struct SceneInstanceSnapshot;
class SceneReferenceDepthPass final {
  public:
    struct Demand {
        bool depth, visibility, objects;
    };
    struct Setup {
        VkExtent2D extent;
        unsigned slots;
        bool stencil;
        const std::string& shaders;
        std::shared_ptr<const ScreenObjectVisibilityNumerics> numerics;
    };
    struct Programs {
        const std::string& directory;
        bool indexed, skinning, culling;
    };
    using Span = std::array<std::uint32_t, 3>;
    using Role = AssetMaterial::ReferenceDepthStencil;
    SceneReferenceDepthPass() = default;
    SceneReferenceDepthPass(const SceneReferenceDepthPass&) = delete;
    SceneReferenceDepthPass& operator=(const SceneReferenceDepthPass&) = delete;
    ~SceneReferenceDepthPass() { reset(); }
    static Demand requested(Demand programs, const CameraViewDescriptor* camera);
    static Demand active(const std::optional<PreparedReferenceCameraView>& camera) noexcept;
    static bool usesStencil(const LoadedAsset&);
    static VkStencilOpState stencilState(Role role) noexcept;
    static std::vector<Span> spans(const std::vector<scene::SceneInstance>&);
    // The backend outlives every frame slot. Both resources publish together.
    void initialize(rhi::IRhi&, Demand, const Setup&);
    void reset() noexcept;
    bool compatible(Demand, const std::shared_ptr<const ScreenObjectVisibilityNumerics>&) const noexcept;
    bool ready() const noexcept { return targets_ != nullptr; }
    bool hasObjects() const noexcept { return objects_ != nullptr; }
    const SceneReferenceDepthTargets& targets() const;
    VkImageView objectView(unsigned slot) const;
    void recordObjects(rhi::ICommandRecorder&, unsigned slot, const SceneInstanceSnapshot&,
                       const PreparedReferenceCameraView&, VkImageView atlas);
    void stage(unsigned slot, bool visibility, bool objects);
    void submit(std::uint64_t submission) noexcept;
    void abandon() noexcept { pending_.reset(); }
    std::optional<SceneReferenceDepthCapture> read() const;
    // Each returned pipeline belongs to the pending resource group immediately.
    void populateDepth(ScenePipelineResources::Depth&, rhi::GraphicsPipelineDesc, Programs,
                       const SceneMaterialSampling&, MaterialUvGradientSupport, bool);
    void populateOutline(ScenePipelineResources::Depth&, rhi::GraphicsPipelineDesc, Programs);

  private:
    struct Submission {
        unsigned slot;
        bool visibilityInputs, objectVisibility;
        std::uint64_t submission;
    };
    std::unique_ptr<SceneReferenceDepthTargets> targets_;
    std::unique_ptr<ScreenObjectVisibilityGpu> objects_;
    std::shared_ptr<const ScreenObjectVisibilityNumerics> numerics_;
    rhi::IRhi* backend_ = nullptr;
    unsigned slots_ = 0;
    bool building_ = false;
    std::optional<Submission> pending_, submitted_;
};
} // namespace azurerender

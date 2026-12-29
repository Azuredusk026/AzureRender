#pragma once

#include "render/FeatureCameraStack.hpp"
#include "render/RenderViewService.hpp"
#include "runtime/camera/CameraRegistry.hpp"

#include <deque>
#include <map>

namespace azurerender {

// A producer can warm a target without sampling it, or consume the last
// submitted image without issuing a new camera draw.
struct CameraTextureRequest {
    CameraId id;
    VkExtent2D extent;
    std::optional<RenderCamera> camera;
    bool sample = false;
    std::vector<CameraId> dependencies;
};

class CameraTargetViews final {
public:
    struct Factories {
        RenderViewService::Factory renderer;
        RenderViewService::PipelineFactory pipeline;
        std::function<void()> drain;
    };
    using Requests = std::vector<CameraTextureRequest>;
    using Samples = std::map<CameraId, RenderViewSample>;
    using Key = std::pair<std::string, std::string>;

    // Resolve dependencies for cameras with feature-owned attachments.
    static void resolveFeatureCameras(FeatureCameraStack& cameras);
    CameraTargetViews();
    ~CameraTargetViews();
    CameraTargetViews(const CameraTargetViews&) = delete;
    CameraTargetViews& operator=(const CameraTargetViews&) = delete;

    bool staged(const Key&) const noexcept;
    void stage(const Key&, const Requests&, const RenderContext&, const std::string& renderer, const Factories&);
    bool prepare(decltype(RenderViewContext::preparedMeshes), SceneViewPreparation*, double budgetMs);
    void discardPrepared() noexcept;
    void activate(const Key&, std::uint64_t submitted);
    void clear(std::uint64_t submitted);
    void complete(std::uint64_t serial);
    void prepareFrame(const Requests&, const RenderContext&, const SceneFrameData&, std::string_view renderer,
                      const Factories&);
    Samples schedule(RenderGraph&, const SceneFrameData&, const RenderContext&, std::uint64_t serial);
    void setCommandBuffer(VkCommandBuffer);
    void submitted(std::uint64_t) noexcept;
    void cancel(std::uint64_t) noexcept;

private:
    struct Set;
    std::unique_ptr<Set> active_, prepared_;
    std::deque<std::pair<std::uint64_t, std::unique_ptr<Set>>> retired_;
    std::uint64_t completed_ = 0;
};
} // namespace azurerender

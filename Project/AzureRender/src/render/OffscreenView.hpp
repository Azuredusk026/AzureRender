#pragma once

#include "render/CameraViewValidation.hpp"
#include "render/OffscreenSurface.hpp"
#include "render/RenderViewService.hpp"
#include "render/ViewRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::detail {
// One attachment generation. A requested lens is a small value, independent
// of the settings currently borrowed by graph callbacks. No per-frame settings copy.
class OffscreenView final {
public:
    OffscreenView(const RenderViewDescriptor& source, const RenderContext& device)
        : descriptor(source),
          pipeline(source.profile.value_or(RendererProfile::select(source.rendererId))), context(device),
          authored_{source.settings.cameraNear, source.settings.cameraFar, source.settings.shadowDistance} {
        validateRenderSettings(descriptor.settings);
        if (descriptor.settings.cameraView) {
            camera_ = *descriptor.settings.cameraView;
            explicitLens_ = true;
        } else {
            camera_.nearPlane = descriptor.settings.cameraNear;
            camera_.farPlane = descriptor.settings.cameraFar;
        }
        setPose(source.cameraPosition, source.cameraTarget);
        requested = false;
        publishCamera();
        context.rendererProfile = &pipeline.profile();
        context.scene = descriptor.scene;
        context.renderSettings = &descriptor.settings;
        context.sceneWorldCoordinates = descriptor.sceneWorldCoordinates;
        context.displayMaskEnabled = true;
        context.qaInstanceCount = 1;
    }

    OffscreenView(const OffscreenView&) = delete;
    OffscreenView& operator=(const OffscreenView&) = delete;
    ~OffscreenView() {
        if (renderer) {
            try { renderer->onUnload(context); } catch (...) {}
        }
    }

    const CameraViewDescriptor& camera() const noexcept { return camera_; }

    void setPose(const std::array<float, 3>& position, const std::array<float, 3>& target) {
        auto next = camera_;
        next.position = position;
        next.target = target;
        setCamera(next, explicitLens_);
    }

    void setCamera(const CameraViewDescriptor& next, bool explicitLens = true) {
        validateCameraView(next, static_cast<float>(descriptor.extent.width) / descriptor.extent.height);
        const auto delta = internal::subtract(next.target, next.position);
        const float distance2 = internal::dot(delta, delta);
        if (!std::isfinite(distance2) || distance2 < 1.e-8F)
            throw std::invalid_argument("Render view camera requires a direction");
        // Match the minimum cascade interval of a live camera, even if the
        // interval is so narrow that its fractional margin rounds to zero.
        const float minimum = std::max(std::nextafter(next.nearPlane, next.farPlane),
                                       next.nearPlane + (next.farPlane - next.nearPlane) * .001F);
        const float coverage = explicitLens ? std::clamp(authored_.distance, minimum, next.farPlane)
                                             : authored_.distance;
        descriptor.settings.shadow.validate(next.nearPlane, coverage);
        camera_ = next;
        coverage_ = coverage;
        explicitLens_ = explicitLens;
        requested = true;
    }

    RenderViewDescriptor resized() const {
        auto next = descriptor;
        next.extent = pendingExtent;
        // A new generation validates the original level ranges, then resolves
        // the requested lens. Do not make a temporary short far plane permanent.
        next.settings.cameraNear = authored_.nearPlane;
        next.settings.cameraFar = authored_.farPlane;
        next.settings.shadowDistance = authored_.distance;
        writeRequest(next);
        return next;
    }

    ViewFrameInput stage(const SceneFrameData& source, const RenderContext& recording, std::size_t index) {
        publishCamera();
        context.currentFrame = recording.currentFrame;
        context.imageIndex = 0;
        frame = source;
        frame.renderSettings = &descriptor.settings;
        frame.currentFrame = recording.currentFrame;
        frame.cameraOverride = true;
        frame.camera = {};
        frame.camera.source = RenderCameraSource::SceneView;
        frame.camera.view = camera_;
        frame.sceneSnapshot = descriptor.useFrameScene && source.sceneSnapshot
            ? source.sceneSnapshot : std::make_shared<const scene::SceneDescription>(descriptor.scene);
        std::copy(camera_.position.begin(), camera_.position.end(), frame.cameraPosition);
        std::copy(camera_.target.begin(), camera_.target.end(), frame.cameraTarget);
        frame.swapchainWidth = context.renderExtent.width;
        frame.swapchainHeight = context.renderExtent.height;
        frame.projectionExtent = descriptor.extent;
        return {frame, context, *surface.targets, renderer.get(), surface.sampling.multisample(),
                surface.sampling.temporal(), index, std::nullopt, nullptr, surface.output.get()};
    }

    RenderViewDescriptor descriptor;
    ViewRenderer pipeline;
    RenderContext context;
    SceneFrameData frame;
    std::unique_ptr<ISceneRenderer> renderer;
    OffscreenSurface surface;
    std::uint64_t lastUse = 0, renderCount = 0;
    std::uint64_t lastRenderSubmission = 0, submittedRenderCount = 0;
    std::uint64_t outputSubmission = 0, sampledSubmission = 0, beforeSample = 0;
    RenderGraph::ResourceId outputResource = UINT32_MAX;
    bool requested = false, loaded = false;
    VkExtent2D pendingExtent{};

private:
    CameraViewDescriptor camera_;
    bool explicitLens_ = false;
    struct Coverage { float nearPlane, farPlane, distance; };
    const Coverage authored_;
    float coverage_ = 0;

    void writeRequest(RenderViewDescriptor& target) const {
        target.cameraPosition = camera_.position;
        target.cameraTarget = camera_.target;
        if (explicitLens_) target.settings.cameraView = camera_;
    }

    void publishCamera() {
        writeRequest(descriptor);
        descriptor.settings.cameraNear = camera_.nearPlane;
        descriptor.settings.cameraFar = camera_.farPlane;
        descriptor.settings.shadowDistance = coverage_;
    }
};
} // namespace azurerender::detail

#include "runtime/CameraTargetViews.hpp"

#include <algorithm>
#include <chrono>

namespace azurerender {
namespace {
RenderContext deviceBase(RenderContext context) {
    context.preparedMeshes = nullptr;
    context.sceneViewPreparation = nullptr;
    context.scene = {};
    static_cast<RenderFrameBindings&>(context) = {};
    return context;
}
} // namespace

struct CameraTargetViews::Set {
    struct Target {
        RenderViewService service;
        RenderViewHandle handle;
        VkExtent2D extent;
        bool ready = false;
        Target(const RenderContext& context, const CameraTextureRequest& request, const std::string& renderer,
               const Factories& factories, bool preload)
            : service(deviceBase(context), factories.renderer, factories.drain, 1, factories.pipeline),
              extent(request.extent) {
            if (!context.renderSettings) throw std::invalid_argument("Target camera requires render settings");
            RenderViewDescriptor desc;
            desc.rendererId = renderer;
            desc.extent = request.extent;
            desc.scene = context.scene;
            desc.sceneWorldCoordinates = context.sceneWorldCoordinates;
            desc.useFrameScene = true;
            desc.settings = *context.renderSettings;
            if (desc.settings.pipeline) desc.featureIds = desc.settings.pipeline->featureIds;
            desc.settings.antiAliasing = 1;
            desc.transfer = ViewColorTransfer::Linear;
            handle = preload ? service.createDeferred(desc) : service.create(desc);
            ready = !preload;
        }
    };
    Key key;
    std::string renderer;
    std::map<CameraId, Target> targets;
    std::vector<Target*> ordered;
    std::vector<CameraId> sampled;
    std::uint64_t lastUse = 0;

    void complete(std::uint64_t serial) {
        for (auto& [id, target] : targets) target.service.complete(serial);
    }

    void prepare(const Requests& requests, const RenderContext& context, const SceneFrameData& frame,
                 const Factories& factories) {
        ordered.clear();
        sampled.clear();
        CameraRegistry registry;
        for (const auto& request : requests) {
            auto found = targets.find(request.id);
            if (found == targets.end()) {
                if (!request.camera) continue;
                if (!frame.sceneSnapshot || renderer.empty())
                    throw std::invalid_argument("Camera texture requires a scene and a renderer");
                auto source = context;
                source.scene = *frame.sceneSnapshot;
                found = targets.try_emplace(request.id, source, request, renderer, factories, false).first;
            }
            auto& target = found->second;
            if (request.sample) sampled.push_back(request.id);
            if (!request.camera) continue;
            if (request.extent.width != target.extent.width || request.extent.height != target.extent.height) {
                target.service.resize(target.handle, request.extent);
                target.extent = request.extent;
            }
            CameraRenderRequest camera;
            camera.cameraId = request.id;
            camera.renderType = CameraRenderType::TargetTexture;
            camera.rendererId = renderer;
            camera.targetHandle = target.handle;
            camera.camera = *request.camera;
            camera.dependsOn = request.dependencies;
            registry.submit(std::move(camera));
        }
        const auto stack = registry.resolve();
        for (const auto& camera : stack.ordered) {
            auto& target = targets.at(camera.cameraId);
            target.service.setCamera(camera.targetHandle, camera.camera.view);
            ordered.push_back(&target);
        }
        // Cached readers still need the cancellation and submission callbacks.
        for (const auto& id : sampled) {
            auto* target = &targets.at(id);
            if (std::find(ordered.begin(), ordered.end(), target) == ordered.end()) ordered.push_back(target);
        }
    }
};

void CameraTargetViews::resolveFeatureCameras(FeatureCameraStack& cameras) {
    CameraRegistry registry;
    CameraRenderRequest base;
    base.cameraId = "view.base";
    base.camera = cameras.base;
    for (const auto& input : cameras.targets) {
        CameraRenderRequest target;
        target.cameraId = input.id;
        target.renderType = CameraRenderType::TargetTexture;
        target.camera = input.camera;
        target.targetHandle = input.handle;
        target.dependsOn = input.dependencies;
        registry.submit(std::move(target));
        base.dependsOn.push_back(input.id);
    }
    registry.submit(std::move(base));
    const auto stack = registry.resolve();
    FeatureCameraStack resolved;
    resolved.targets.reserve(cameras.targets.size());
    for (const auto& request : stack.ordered) {
        if (request.renderType == CameraRenderType::Base)
            resolved.base = request.camera;
        else
            resolved.targets.push_back({request.cameraId, request.targetHandle, request.camera, request.dependsOn});
    }
    cameras = std::move(resolved);
}

CameraTargetViews::CameraTargetViews() = default;
CameraTargetViews::~CameraTargetViews() = default;

bool CameraTargetViews::staged(const Key& key) const noexcept {
    return prepared_ && prepared_->key == key;
}

void CameraTargetViews::stage(const Key& key, const Requests& requests, const RenderContext& context,
                              const std::string& renderer, const Factories& factories) {
    discardPrepared();
    auto next = std::make_unique<Set>();
    next->key = key;
    next->renderer = renderer;
    for (const auto& request : requests) {
        if (!next->targets.try_emplace(request.id, context, request, renderer, factories, true).second)
            throw std::invalid_argument("Duplicate target camera in level");
    }
    prepared_ = std::move(next);
}

bool CameraTargetViews::prepare(decltype(RenderViewContext::preparedMeshes) meshes,
                                SceneViewPreparation* shared, double budgetMs) {
    if (!prepared_) throw std::logic_error("Missing staged camera targets");
    const auto start = std::chrono::steady_clock::now();
    bool advanced = false;
    try {
        for (auto& [id, target] : prepared_->targets) {
            if (target.ready) continue;
            const auto elapsed = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            if (advanced && budgetMs > 0 && elapsed >= budgetMs) return false;
            const double remaining = advanced && budgetMs > 0 ? budgetMs - elapsed : budgetMs;
            target.ready = target.service.prepare(target.handle, meshes, remaining, false, shared);
            advanced = true;
            if (!target.ready) return false;
        }
    } catch (...) { discardPrepared(); throw; }
    return true;
}

void CameraTargetViews::discardPrepared() noexcept { prepared_.reset(); }

void CameraTargetViews::activate(const Key& key, std::uint64_t submitted) {
    if (prepared_ && prepared_->key != key) throw std::logic_error("Prepared camera targets belong to another level");
    if (prepared_) for (const auto& [id, target] : prepared_->targets)
        if (!target.ready) throw std::logic_error("Cannot activate an unfinished camera target");
    clear(submitted);
    active_ = std::move(prepared_);
}

void CameraTargetViews::clear(std::uint64_t submitted) {
    if (active_ && active_->lastUse > completed_ && submitted > completed_)
        retired_.emplace_back(submitted, std::move(active_));
    active_.reset();
}

void CameraTargetViews::complete(std::uint64_t serial) {
    completed_ = std::max(completed_, serial);
    if (active_) active_->complete(completed_);
    while (!retired_.empty() && retired_.front().first <= completed_) {
        retired_.front().second->complete(completed_);
        retired_.pop_front();
    }
}

void CameraTargetViews::prepareFrame(const Requests& requests, const RenderContext& context,
                                    const SceneFrameData& frame, std::string_view renderer,
                                    const Factories& factories) {
    if (!active_ && requests.empty()) return;
    if (!active_) {
        active_ = std::make_unique<Set>();
        active_->renderer = renderer;
    }
    active_->prepare(requests, context, frame, factories);
}

CameraTargetViews::Samples CameraTargetViews::schedule(RenderGraph& graph, const SceneFrameData& frame,
                                                       const RenderContext& context, std::uint64_t serial) {
    Samples samples;
    if (!active_) return samples;
    for (auto* target : active_->ordered) target->service.schedule(graph, frame, context, serial);
    for (const auto& id : active_->sampled) {
        auto& target = active_->targets.at(id);
        if (const auto sample = target.service.sampleForGraph(target.handle, graph, serial))
            samples.emplace(id, *sample);
    }
    return samples;
}

void CameraTargetViews::setCommandBuffer(VkCommandBuffer command) {
    if (active_) for (auto* target : active_->ordered) target->service.setScheduledCommandBuffer(command);
}

void CameraTargetViews::submitted(std::uint64_t serial) noexcept {
    if (!active_ || active_->ordered.empty()) return;
    active_->lastUse = serial;
    for (auto* target : active_->ordered) target->service.submitted(serial);
    active_->ordered.clear();
}

void CameraTargetViews::cancel(std::uint64_t serial) noexcept {
    if (!active_) return;
    for (auto* target : active_->ordered) target->service.cancel(serial);
    active_->ordered.clear();
}
} // namespace azurerender

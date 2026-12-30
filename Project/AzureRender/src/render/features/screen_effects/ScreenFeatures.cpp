#include "render/features/screen_effects/ScreenFeatureContext.hpp"

#include <algorithm>

namespace azurerender {

struct ScreenFeatures::Impl {
    RenderContext generation;
    screen::Scope scope;
    ExecutableRenderFeatureRegistry registry;
    std::vector<std::unique_ptr<IExecutableRenderFeature>> attached;
    std::vector<IExecutableRenderFeature*> active;
    std::vector<std::string> selected;

    Impl(const RenderContext& context, const RenderTargetPool& targets, ScreenConfiguration config)
        : scope{targets, config} {
        static_cast<RenderDeviceContext&>(generation) = context.deviceContext();
        generation.renderExtent = context.renderExtent;
        generation.shaderDirectory = context.shaderDirectory;
        scope.status.bloom.requested = config.bloom;
        screen::registerDisplayFeatures(registry, scope);
        screen::registerEffectFeatures(registry, scope);
        screen::registerFrameHold(registry, scope);
    }
    ~Impl() {
        for (auto it = attached.rbegin(); it != attached.rend(); ++it) (*it)->detach(generation);
    }

    void select(const RendererProfile& profile) {
        if (profile.features == selected) return;
        if (!profile.enables("display")) throw std::invalid_argument("A screen profile requires display");
        std::vector<IExecutableRenderFeature*> next;
        const auto descriptors = registry.descriptors();
        attached.reserve(descriptors.size());
        for (const auto& desc : descriptors) {
            if (!profile.enables(desc.id)) continue;
            for (const auto& dep : desc.dependencies)
                if (!profile.enables(dep)) throw std::invalid_argument(desc.id + " requires " + dep);
            const auto found = std::find_if(attached.begin(), attached.end(),
                [&](const auto& feature) { return feature->name() == desc.id; });
            if (found != attached.end()) next.push_back(found->get());
            else {
                auto feature = registry.create(desc.id);
                try { feature->attach(generation); }
                catch (...) { feature->detach(generation); throw; }
                next.push_back(feature.get());
                attached.push_back(std::move(feature));
            }
        }
        const auto event = [](auto* feature) { return feature->passEvent(RenderFeatureStage::PostProcess); };
        std::stable_sort(next.begin(), next.end(), [&](auto* a, auto* b) { return event(a) < event(b); });
        selected = profile.features;
        active = std::move(next);
    }

    void finish() noexcept {
        scope.view = nullptr;
        scope.composition = {};
        scope.hud = {};
        scope.bloomView = VK_NULL_HANDLE;
        scope.bloomSampler = VK_NULL_HANDLE;
    }
};

ScreenFeatures::ScreenFeatures(const RenderContext& context, const RenderTargetPool& targets,
                               ScreenConfiguration config, const RendererProfile& profile)
    : impl_(std::make_unique<Impl>(context, targets, config)) {
    impl_->select(profile);
}
ScreenFeatures::~ScreenFeatures() { abandoned(); }
const ScreenStatus& ScreenFeatures::status() const noexcept { return impl_->scope.status; }
bool ScreenFeatures::pending() const noexcept { return impl_->scope.view != nullptr; }

void ScreenFeatures::prepare(const RendererProfile& profile, const ViewFrameInput& view) {
    auto& s = impl_->scope;
    if (s.view) throw std::logic_error("Previous screen frame is still pending");
    if (&s.targets != &view.targets || !view.screen || !view.frame.renderSettings)
        throw std::invalid_argument("Missing screen settings or mismatched view targets");
    impl_->select(profile);
    s.retired.complete(view.screen->completed);
    s.view = &view;
    s.status.bloom.appliedLevels = 0;
    try {
        for (auto* feature : impl_->active) feature->prepare(view.frame);
    } catch (...) {
        abandoned();
        throw;
    }
}

std::size_t ScreenFeatures::declare(RenderGraph& graph, const ViewFrameInput& view, const RenderedView& result,
                                    RenderGraphBlackboard& board) {
    auto& s = impl_->scope;
    if (s.view != &view) throw std::logic_error("Screen declaration requires this frame's preparation");
    if (const auto* opaque = board.find(universal::opaqueColor)) {
        const auto texture = graph.resources().at(*opaque).view;
        if (texture) board.publish(screen::opaqueColor, ScreenSample{texture, *opaque});
    }
    board.publish(screen::resolvedDisplay, screen::ResolvedDisplay{result.displayMask, result.displayHistory,
                  result.temporal, view.multisampling != nullptr});
    if (s.input().secondaryViews) {
        if (const auto sample = s.input().secondaryViews(graph)) board.publish(screen::secondaryColor, *sample);
    }
    std::size_t scenePassCount = graph.passes().size();
    for (auto* feature : impl_->active) {
        feature->declarePasses(graph, result.resources, view.context, board);
        if (feature->passEvent(RenderFeatureStage::PostProcess) < RenderPassEvent::PostProcess)
            scenePassCount = graph.passes().size();
    }
    auto output = s.input().output;
    output.hud = s.hud;
    s.composition.schedule(graph, output);
    return scenePassCount;
}

void ScreenFeatures::submitted(std::uint64_t serial) noexcept {
    if (!impl_->scope.view) return;
    for (auto* feature : impl_->active) feature->onFrameSubmitted(serial);
    impl_->finish();
}

void ScreenFeatures::abandoned() noexcept {
    if (!impl_->scope.view) return;
    for (auto* feature : impl_->active) feature->onFrameAbandoned();
    impl_->finish();
}
} // namespace azurerender

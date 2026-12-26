#include "extensions/RenderPipeline.hpp"

namespace azurerender {
namespace {

class RenderPipeline final : public ISceneRenderer {
public:
    RenderPipeline(std::unique_ptr<ISceneRenderer> renderer,
                   std::vector<std::unique_ptr<IExecutableRenderFeature>> features, std::string id = {})
        : id_(std::move(id)), renderer_(std::move(renderer)), features_(std::move(features)) {
        if (!renderer_) throw std::invalid_argument("Render pipeline requires a scene renderer");
    }

    std::string_view name() const noexcept override { return id_.empty() ? renderer_->name() : std::string_view(id_); }
    SceneRendererCapabilities capabilities() const override {
        auto result = renderer_->capabilities();
        for (const auto& feature : features_)
            result.supportsMultisampleShading = result.supportsMultisampleShading && feature->supportsMultisampleShading();
        return result;
    }

    void onLoad(const RenderContext& context) override {
        if (state_ != State::Closed) throw std::logic_error("Render pipeline is already opening or open");
        state_ = State::Opening;
        try {
            renderer_->onLoad(context);
            attach(context);
        } catch (...) {
            rollback(context);
            throw;
        }
    }

    bool prepareLoad(const RenderContext& context, double budgetMs) override {
        if (state_ == State::Open) return true;
        state_ = State::Opening;
        try {
            if (!renderer_->prepareLoad(context, budgetMs)) return false;
            attach(context);
            return true;
        } catch (...) {
            rollback(context);
            throw;
        }
    }

    bool reuseScene(const RenderContext& context) override {
        return features_.empty() && renderer_->reuseScene(context);
    }

    void onSwapchainRecreate(const RenderContext& context) override {
        requireFeatureReadiness();
        renderer_->onSwapchainRecreate(context);
        for (auto& feature : features_) feature->resize(context);
    }

    void onViewportResize(const RenderContext& context) override {
        requireFeatureReadiness();
        renderer_->onViewportResize(context);
        for (auto& feature : features_) feature->resize(context);
    }

    void updateFrame(const SceneFrameData& frame) override {
        requireFeatureReadiness();
        renderer_->updateFrame(frame);
        for (auto& feature : features_) feature->prepare(frame);
    }

    void retireLocalRead(unsigned slot, rhi::LocalReadReport& report) override {
        renderer_->retireLocalRead(slot, report);
    }

    void registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                        const RenderContext& context) override {
        requireFeatureReadiness();
        if (features_.empty()) {
            renderer_->registerPasses(graph, resources, context);
            return;
        }
        RenderGraphBlackboard viewResources;
        std::size_t previousBegin = graph.passes().size();
        std::size_t previousEnd = previousBegin;
        for (const auto stage : {RenderFeatureStage::ComputePrepass, RenderFeatureStage::Shadow,
                 RenderFeatureStage::SkyAtmosphere, RenderFeatureStage::OpaqueScene, RenderFeatureStage::WaterSurface,
                 RenderFeatureStage::Volumetric, RenderFeatureStage::Transparent, RenderFeatureStage::PostProcess}) {
            const auto begin = graph.passes().size();
            registerStagePasses(stage, graph, resources, context, viewResources);
            const auto end = graph.passes().size();
            if (begin == end) continue;
            for (auto pass = begin; pass < end; ++pass)
                for (auto prior = previousBegin; prior < previousEnd; ++prior)
                    graph.dependsOn(static_cast<RenderGraph::PassId>(pass), static_cast<RenderGraph::PassId>(prior));
            previousBegin = begin;
            previousEnd = end;
        }
    }

    void registerStagePasses(RenderFeatureStage stage,RenderGraph& graph,const SceneGraphResources& resources,
                             const RenderContext& context,RenderGraphBlackboard& board) override {
        requireFeatureReadiness();
        renderer_->registerStagePasses(stage,graph,resources,context,board);
        for (auto& feature : features_) {
            if (feature->participatesIn(stage)) feature->declareStagePasses(stage,graph,resources,context,board);
        }
    }

    void recordScene(const RenderContext& context) override { renderer_->recordScene(context); }
    void onFrameSubmitted(std::uint64_t submission) noexcept override {
        renderer_->onFrameSubmitted(submission);
        for (auto& feature : features_) feature->onFrameSubmitted(submission);
    }
    void onFrameAbandoned() noexcept override {
        renderer_->onFrameAbandoned();
        for (auto& feature : features_) feature->onFrameAbandoned();
    }

    void onUnload(const RenderContext& context) override {
        if (state_ == State::Closed) return;
        while (attached_ > 0) features_[--attached_]->detach(context);
        state_ = State::Closed;
        renderer_->onUnload(context);
    }

    void appendHudText(std::ostringstream& text) const override { renderer_->appendHudText(text); }
    const RendererSceneState* sceneState() const noexcept override { return renderer_->sceneState(); }
    void onAnimationKey(int key, int action) override { renderer_->onAnimationKey(key, action); }
    void restartPlayback() override { renderer_->restartPlayback(); }
    void setPlaybackPlaying(bool playing) override { renderer_->setPlaybackPlaying(playing); }
    void appendCaptureManifestFields(std::ostream& output) const override {
        renderer_->appendCaptureManifestFields(output);
    }
    std::optional<SceneReferenceDepthCapture> readReferenceSceneDepth() const override {
        return renderer_->readReferenceSceneDepth();
    }
    std::string_view diagnosticViewName(std::uint32_t index) const noexcept override {
        return renderer_->diagnosticViewName(index);
    }

private:
    enum class State { Closed, Opening, Open };

    void requireFeatureReadiness() const {
        if (!features_.empty() && state_ != State::Open) throw std::logic_error("Render pipeline is not ready");
    }

    void attach(const RenderContext& context) {
        for (auto& feature : features_) {
            ++attached_;
            feature->attach(context);
        }
        state_ = State::Open;
    }

    void rollback(const RenderContext& context) noexcept {
        try {
            onUnload(context);
        } catch (...) {
            // Preserve the failure that initiated this rollback.
        }
    }

    std::string id_;
    std::unique_ptr<ISceneRenderer> renderer_;
    std::vector<std::unique_ptr<IExecutableRenderFeature>> features_;
    std::size_t attached_ = 0;
    State state_ = State::Closed;
};

}  // namespace

std::unique_ptr<ISceneRenderer> createRenderPipeline(const SceneRendererRegistry& renderers,
    const ExecutableRenderFeatureRegistry& features, const RenderPipelineSelection& selection) {
    return composeRenderPipeline([&] { return renderers.create(selection.pipelineId); }, features, selection);
}

std::unique_ptr<ISceneRenderer> composeRenderPipeline(const std::function<std::unique_ptr<ISceneRenderer>()>& createRenderer,
    const ExecutableRenderFeatureRegistry& features, const RenderPipelineSelection& selection) {
    std::unordered_set<std::string> selected;
    for (const auto& id : selection.featureIds) {
        if (!selected.insert(id).second) throw std::invalid_argument("Duplicate selected render feature: " + id);
        if (!features.contains(id)) throw std::invalid_argument("Unknown render feature: " + id);
    }
    const auto descriptors = features.descriptors();
    for (const auto& descriptor : descriptors) {
        if (!selected.count(descriptor.id)) continue;
        for (const auto& dependency : descriptor.dependencies) {
            if (!selected.count(dependency)) {
                throw std::invalid_argument("Render feature '" + descriptor.id
                    + "' has missing selected dependency: " + dependency);
            }
        }
    }
    auto renderer = createRenderer();
    std::vector<std::unique_ptr<IExecutableRenderFeature>> chain;
    chain.reserve(selected.size());
    for (const auto& descriptor : descriptors) {
        if (selected.count(descriptor.id)) chain.push_back(features.create(descriptor.id));
    }
    return std::make_unique<RenderPipeline>(std::move(renderer), std::move(chain), selection.pipelineId);
}

std::unique_ptr<ISceneRenderer> adaptLegacyRenderer(std::unique_ptr<ISceneRenderer> renderer) {
    return std::make_unique<RenderPipeline>(std::move(renderer),
        std::vector<std::unique_ptr<IExecutableRenderFeature>>{});
}

}  // namespace azurerender

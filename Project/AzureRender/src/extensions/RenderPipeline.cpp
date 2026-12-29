#include "extensions/RenderPipeline.hpp"
#include "render/UniversalFrameData.hpp"

#include <algorithm>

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
        if (!features_.empty()) frameData_.update(frame);
    }

    void retireLocalRead(unsigned slot, rhi::LocalReadReport& report) override {
        renderer_->retireLocalRead(slot, report);
    }

    void registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                        const RenderContext& context) override {
        RenderGraphBlackboard board;
        if (!features_.empty()) frameData_.publish(context.viewContext(), context.frameContext(board), resources);
        registerViewPasses(graph, resources, context, board);
    }

    void registerViewPasses(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                            RenderGraphBlackboard& board) override {
        requireFeatureReadiness();
        if (features_.empty()) {
            renderer_->registerViewPasses(graph, resources, context, board);
            return;
        }
        declare(graph, resources, context, board, std::nullopt);
    }

    void registerStagePasses(RenderFeatureStage stage,RenderGraph& graph,const SceneGraphResources& resources,
                             const RenderContext& context,RenderGraphBlackboard& board) override {
        requireFeatureReadiness();
        if (!features_.empty() && !board.find(universal::camera))
            frameData_.publish(context.viewContext(), context.frameContext(board), resources);
        declare(graph, resources, context, board, stage);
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
        frameData_ = {};
        state_ = State::Closed;
        renderer_->onUnload(context);
    }

    void appendHudText(std::ostringstream& text) const override { renderer_->appendHudText(text); }
    const RendererSceneState* sceneState() const noexcept override { return renderer_->sceneState(); }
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

    struct Declaration {
        RenderPassEvent event;
        RenderFeatureStage stage;
        IExecutableRenderFeature* feature; // null denotes the scene renderer
    };

    void declare(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                 RenderGraphBlackboard& board, std::optional<RenderFeatureStage> only) {
        // Membership can change during prepare(). Reuse the view's scratch space.
        declarations_.clear();
        for (const auto [stage, event] : kRenderStageEvents) {
            if (only && *only != stage) continue;
            declarations_.push_back({event, stage, nullptr});
            for (const auto& feature : features_) {
                if (feature->participatesIn(stage))
                    declarations_.push_back({feature->passEvent(stage), stage, feature.get()});
            }
        }
        // Publish blackboard values in event order. Equal events retain registry
        // order. Only resource hazards and explicit edges constrain execution.
        std::stable_sort(declarations_.begin(), declarations_.end(),
                         [](const auto& a, const auto& b) { return a.event < b.event; });
        for (const auto& entry : declarations_) {
            if (entry.feature)
                entry.feature->declareStagePasses(entry.stage, graph, resources, context, board);
            else
                renderer_->registerStagePasses(entry.stage, graph, resources, context, board);
        }
    }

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
    std::vector<Declaration> declarations_;
    UniversalFrameData frameData_;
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

#pragma once
#include "extensions/ISceneRenderer.hpp"
#include "extensions/IStudioLightReceiver.hpp"
#include "extensions/RenderFeatureSchedule.hpp"
#include <memory>

namespace azurerender {
namespace mesh {
struct MeshResources;
struct MeshFeatureSet;
class MeshPrograms;
class MeshFrameBuilder;
class MeshAssetLoader;
} // namespace mesh

class CharacterSceneRenderer final : public ISceneRenderer, public IStudioLightReceiver {
public:
    explicit CharacterSceneRenderer(bool localLighting = false);
    CharacterSceneRenderer(const CharacterSceneRenderer&) = delete;
    CharacterSceneRenderer& operator=(const CharacterSceneRenderer&) = delete;
    ~CharacterSceneRenderer() override;

    [[nodiscard]] std::string_view name() const noexcept override {
        return localLighting_ ? "character.npr" : "character";
    }
    [[nodiscard]] SceneRendererCapabilities capabilities() const override;
    void onLoad(const RenderContext& context) override;
    bool prepareLoad(const RenderContext& context, double budgetMs) override;
    bool reuseScene(const RenderContext& context) override;
    bool acceptsStudioLight(const SkySettings&) const override;
    void replaceStudioLight(const SkySettings&, const EnvironmentImage&) override;
    void onSwapchainRecreate(const RenderContext& context) override;
    void onViewportResize(const RenderContext& context) override;
    void updateFrame(const SceneFrameData& frame) override;
    void onFrameSubmitted(std::uint64_t submission) noexcept override;
    void onFrameAbandoned() noexcept override;
    std::optional<SceneReferenceDepthCapture> readReferenceSceneDepth() const override;
    void recordScene(const RenderContext& context) override;
    const std::vector<IExecutableRenderFeature*>* sceneFeatures() const noexcept override;
    void registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                        const RenderContext& context) override;
    void registerViewPasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                            RenderGraphBlackboard&) override;
    void registerStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&, const RenderContext&,
                             RenderGraphBlackboard&) override;
    void onUnload(const RenderContext& context) override;
    void retireLocalRead(unsigned, rhi::LocalReadReport&) override;
    void appendHudText(std::ostringstream& text) const override;
    [[nodiscard]] const RendererSceneState* sceneState() const noexcept override;
    void appendCaptureManifestFields(std::ostream& json) const override;

private:
    const bool localLighting_;
    std::unique_ptr<mesh::MeshResources> data_;
    std::unique_ptr<mesh::MeshFeatureSet> features_;
    std::unique_ptr<mesh::MeshPrograms> programs_;
    std::unique_ptr<mesh::MeshFrameBuilder> frame_;
    std::unique_ptr<mesh::MeshAssetLoader> loader_;
    RenderFeatureSchedule schedule_;
    void invalidateTemporalHistory() noexcept;
};
} // namespace azurerender

#pragma once

#include "assets/GltfLoader.hpp"
#include "assets/TextureMipChain.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "foundation/ImmutableBytes.hpp"
#include "render/ClusteredLightGrid.hpp"
#include "render/ComputedMaterialView.hpp"
#include "render/DeformedBounds.hpp"
#include "render/EnvironmentCubeTexture.hpp"
#include "render/GpuCullingResources.hpp"
#include "render/GpuTransparentIndexSort.hpp"
#include "render/IrradianceVolume.hpp"
#include "render/PlanarReflectionGpu.hpp"
#include "render/SceneIndirectLight.hpp"
#include "render/sky/SkyLayerUniform.hpp"
#include "render/LightBuffer.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/MorphGpuData.hpp"
#include "render/ObjectShadowAtlas.hpp"
#include "render/OctahedralEnvironmentGpu.hpp"
#include "render/OutlineProjectionResources.hpp"
#include "render/ProjectedScreenReflectionGpu.hpp"
#include "render/ReferenceRasterFrustum.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "render/ReflectionReprojection.hpp"
#include "render/RenderSettings.hpp"
#include "render/SceneInstanceGpuData.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/SceneMultisampling.hpp"
#include "render/ScreenReflectionGpu.hpp"
#include "render/ShadowHistoryCache.hpp"
#include "render/ShadowHistoryPolicy.hpp"
#include "render/ShadowTileBounds.hpp"
#include "render/SkinningBatch.hpp"
#include "render/StableDepthOrder.hpp"
#include "render/StaticSkinningOutputCache.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include "render/TemporalViewState.hpp"
#include "render/TransparentTopology.hpp"
#include "render/scene_passes/SceneDescriptorBindings.hpp"
#include "render/scene_passes/SceneDiagnostics.hpp"
#include "render/scene_passes/SceneMaterialFrame.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "render/scene_passes/SceneMotionPass.hpp"
#include "render/scene_passes/SceneOcclusionPass.hpp"
#include "render/scene_passes/ScenePipelineResources.hpp"
#include "render/ScenePlaybackSnapshot.hpp"
#include "render/scene_passes/SceneRadianceSelection.hpp"
#include "render/scene_passes/SceneReferenceDepthPass.hpp"
#include "render/scene_passes/SceneSurfaceOverlays.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "rhi/Rhi.hpp"
#include "rhi/VulkanLocalReadPass.hpp"
#include "scene/Frustum.hpp"
#include "scene/RenderBatching.hpp"
#include "scene/SceneDescription.hpp"
#include "scene/SceneTransformCache.hpp"
#include "scenes/CharacterGraphFeatures.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshLighting.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "scenes/mesh/ReflectionResources.hpp"
#include "scenes/mesh/OutlineResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "scenes/SceneShadowBinding.hpp"
#include "scenes/StaticSnapshotReuse.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace azurerender {

struct SceneMaterialCache;

// One view owns its mesh inventory, GPU resources and temporal history.
// Graph callbacks borrow completed resources and immutable frame snapshots.
class CharacterSceneRenderer final : public ISceneRenderer {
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
    void onSwapchainRecreate(const RenderContext& context) override;
    void onViewportResize(const RenderContext& context) override;
    void updateFrame(const SceneFrameData& frame) override;
    void onFrameSubmitted(std::uint64_t submission) noexcept override;
    void onFrameAbandoned() noexcept override;
    std::optional<SceneReferenceDepthCapture> readReferenceSceneDepth() const override;
    void recordScene(const RenderContext& context) override;
    void registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                        const RenderContext& context) override;
    void registerViewPasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                            RenderGraphBlackboard&) override;
    void registerStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&, const RenderContext&,
                             RenderGraphBlackboard&) override;
    void onUnload(const RenderContext& context) override;
    void retireLocalRead(unsigned slot, rhi::LocalReadReport& report) override {
        if (outline_.localPass) outline_.localPass->retire(slot, report);
    }
    void appendHudText(std::ostringstream& text) const override;
    [[nodiscard]] const RendererSceneState* sceneState() const noexcept override;
    void appendCaptureManifestFields(std::ostream& json) const override;

private:
    RenderDeviceContext device_;
    mesh::MeshViewData view_;
    mesh::MeshInventory inventory_;
    mesh::MeshMaterialResources bindings_;
    mesh::MeshLighting lighting_;
    mesh::GeometryResources skin_;
    mesh::ShadowResources shadows_;
    mesh::ReflectionResources reflection_;
    mesh::OutlineResources outline_;
    mesh::SurfaceResources surface_;

    void declareGeometryInputs(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                               RenderGraphBlackboard&);
    void declareOpaquePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                             RenderGraphBlackboard&);
    struct ReferenceVisibility;
    struct DepthCommands;
    struct MainCounters;
    std::optional<CharacterResource> declareCulling(RenderGraph&, const RenderContext&,
                                                    const SceneInstanceSnapshot&);
    std::optional<ReferenceVisibility> declareReferenceDepth(RenderGraph&, const CharacterGeometryBindings&,
                                                             std::optional<CharacterResource> objectAtlas);
    DepthCommands declareDepthCommands(RenderGraph&, const SceneGraphResources&, const CharacterGeometryBindings&,
                                       CharacterResource radiance, const std::shared_ptr<MainCounters>&);
    RenderGraph::PassId declareMaterialDraws(RenderGraph&, const SceneGraphResources&,
                                             const CharacterGeometryBindings&,
                                             const std::shared_ptr<MainCounters>&);
    void finishMaterialDraws(const RenderContext&, rhi::ICommandRecorder&);
    friend class CharacterShadowFeature;
    CharacterShadowFeature shadowFeature_{*this};
    friend class CharacterOutlineFeature;
    CharacterOutlineFeature outlineFeature_{*this};
    friend class CharacterReflectionFeature;
    CharacterReflectionFeature reflectionFeature_{*this};
    void declareMotionInputs(RenderGraph&, RenderGraph::PassId, const RenderContext&,
                             const CharacterGeometryBindings&, std::optional<CharacterResource>) const;
    void invalidateTemporalHistory() noexcept;
    void initializeMotion(const RenderContext&);
    void prepareMotion();
    void prepareTemporalFrame(const SceneFrameData&);
    SceneMaterialFrame materialFrame() const noexcept;
    void releaseGraphicsPipelines() noexcept;
    struct PipelineBuild;
    static SceneReferenceDepthPass::Demand referenceDemand(const RenderContext&);
    void populateGraphicsPipelines(const RenderContext&, ScenePipelineResources::View&);
    void createOpaquePipelines(const PipelineBuild&);
    void createSnapshotDepthPipelines(const PipelineBuild&);
    void createOutlinePipelines(const PipelineBuild&, const rhi::GraphicsPipelineDesc&);
    void createViewPipelines(const PipelineBuild&, const rhi::GraphicsPipelineDesc&);
    void prepareLocalTransport(const SceneFrameData& frame);
    std::shared_ptr<const PlanarReflectionGpu::Draws> freezeReflectionDraws(std::size_t slot) const;
    VkPipeline hairIntegralPipeline(const AssetMaterial&, bool mirrored, bool snapshot) const;
    SceneShadowBinding shadowBinding() const noexcept {
        return {shadows_.imageView, shadows_.sampler, shadows_.cascadeResolution, shadows_.activeShadowCascades};
    }
    void initializeLoad(const RenderContext& context, bool blocking);
    void bindLoadContext(const RenderContext&);
    void preparePreview(LoadedAsset& primary, const std::string& resolvedAssetPath);
    std::size_t prepareMeshes(const RenderContext&, const scene::ResourceLayout&, SceneMaterialCache&,
                              bool blocking);
    void queueMeshUpload(std::size_t key);
    void queueOutlineProjection(const RenderContext&);
    void configureMaterialAccess(const RenderContext&);
    void queueViewResources(const RenderContext&);
    void enqueueLoad(std::string label, double& elapsed, std::function<void()> action, bool alwaysReport = false);
    static std::uint64_t stableSceneLightId(std::string_view id);
    std::deque<std::function<void()>> loadJobs_;
    std::optional<RenderContext> graphicsPreparationContext_;
    std::future<void> graphicsPreparation_;
    bool finishPreparedGraphics();
    bool loadInitialized_ = false;
    SceneDiagnostics::LoadTimings loadTimings_;
    std::uint64_t decodedMaterialPixelBytes_ = 0;

    void createScreenReflectionResources(const RenderContext&);
    void destroyScreenReflectionResources();
    void destroyReflectionHistoryResources();
    void createReflectionMotionResources(const RenderContext&);
    void createProjectedHistoryLayer(const RenderContext&);
    void destroyProjectedHistoryLayer() noexcept;
    rhi::RenderPassBeginDesc projectedHistoryLayerBegin(const RenderContext&) const;
    bool screenReflectionTemporalPrepared() const noexcept {
        return reflection_.reprojection || reflection_.projectedReflectionHistoryPrepared;
    }
    bool reflectionHistoryAvailable(unsigned slot) const noexcept;
    void recordScreenReflection(rhi::ICommandRecorder&, unsigned, const ReflectionTraceInputs&,
                                const ReflectionTraceView&, const ScreenSpaceReflectionSettings&);
    VkFramebuffer reflectionMotionFramebuffer(unsigned slot) const;
    void publishScreenReflectionOutput(unsigned frame);
    bool screenReflectionPrepared() const noexcept {
        return reflection_.screenReflections || reflection_.projectedReflections;
    }
    ReflectionFilterOutput screenReflectionOutput(unsigned slot) const;
    const char* screenReflectionProducer(unsigned slot) const;
    std::string screenReflectionFallback(unsigned slot) const;
    VkRenderPass snapshotPass() const {
        return surface_.snapshotMultisampling ? surface_.snapshotMultisampling->renderPass()
                                              : surface_.overlayDepthPass;
    }
    VkFramebuffer snapshotFramebuffer(std::uint32_t slot) const {
        return surface_.snapshotMultisampling ? surface_.snapshotMultisampling->framebuffer(slot)
                                              : surface_.overlayDepthFramebuffers.at(slot);
    }
    std::uint32_t snapshotColorAttachmentCount() const noexcept {
        return surface_.surfaceRadiance ? 6U : (surface_.singlePassOpaquePrepared ? 5U : 2U);
    }
    void createOpaqueSsrResolveDescriptors();
    void writeOpaqueSsrResolveDescriptors();
    void destroyOpaqueSsrResolveDescriptors() noexcept;
    void recordSinglePassOpaqueResolve(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                                       rhi::ICommandRecorder& commands, SceneSubmissionCounters* counters);
    void prepareOutlineMaskResources(const std::vector<std::vector<float>>& opacities, RecordingBufferSet& buffers);
    void recordOutlineMask(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                           rhi::ICommandRecorder& commands);
    void configureOcclusionExtent(const RenderContext&);
    VkFormat snapshotSurfaceFormat(const RenderContext&) const;
    void createSnapshotAttachments(const RenderContext&, SceneMultisampling::SourcePassLease previous = {});
    void releaseSnapshotAttachments();
    void createOverlayDepth(const RenderContext& context);
    void destroyOverlayDepth();
    void recordOverlayDepth(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                            rhi::ICommandRecorder& commands);
    void recordSurfaceOverlays(const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands,
                               SceneSurfaceOverlays::Target target, SceneSubmissionCounters* counters = nullptr);
    enum class DepthCoverageMode {
        SnapshotDepth,
        SnapshotColor,
        SnapshotPrefill,
        MainPrefill,
        RadianceValidation,
        ReferenceDepth
    };
    void recordDepthCoverage(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                             rhi::ICommandRecorder& commands, DepthCoverageMode mode,
                             SceneSubmissionCounters* counters = nullptr);
    enum class OutlineShellPass { Color, SnapshotDepth, ReferenceDepth };
    void recordOutlineShells(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                             rhi::ICommandRecorder& commands, const std::vector<scene::InstanceSpan>& spans,
                             OutlineShellPass pass, SceneSubmissionCounters* counters = nullptr,
                             std::optional<std::size_t> spanIndex = std::nullopt);

    bool prepareStaticDraws(const RenderContext&, std::uint64_t previous);

    const bool localLighting_;
    RenderGraph::PassId declareLocalLighting(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                                             rhi::VulkanLocalReadPass::Draw, rhi::VulkanLocalReadPass::Draw);
    bool prepareGpuTransparentIndices(std::size_t, const internal::Vector3&);

    SceneOcclusionPass::Attachments occlusionAttachments(const RenderContext&) const;
    bool mainDepthSplitActive(const RenderContext&) const;
    void initializeShadowHistory(const RenderContext&);
    void destroyShadowHistory() noexcept;
    void prepareShadowHistory();
    void recordShadowHistoryReady(rhi::ICommandRecorder&, unsigned);
    void recordShadowHistoryReadback(rhi::ICommandRecorder&, unsigned);
    void commitShadowHistory(std::uint64_t) noexcept;
    void cancelShadowHistory() noexcept;
    std::uint32_t materialOriginFirstInstance(const AssetMaterial& material, const SceneInstanceSnapshot* snapshot,
                                              std::uint32_t first, std::uint32_t count) const;
    void prepareTransparentIndices();

    void ensureCachedMeshFrameInfo(const std::array<float, 2>& morphWeights);
    const mesh::GridVariant* updateIrradianceVariant(std::size_t frame);
    void noteSkinningOutputRecorded(mesh::SkinningOutputTicket ticket);
    void commitSkinningOutputs(std::uint64_t submission) noexcept;
    void abandonSkinningOutputs() noexcept;
    void recordOrderedStencil(const SceneInstanceSnapshot&, rhi::ICommandRecorder&, SceneSubmissionCounters*,
                              bool early);

    void ensureInstanceCapacity();
    void prepareInstancePoses(const SceneFrameData& frame);
    std::array<float, 4> instanceFaceLight(const LoadedAsset& mesh, const AssetPose& pose,
                                           const internal::Matrix4& model) const;
    internal::Matrix4 instanceFaceFrame(const LoadedAsset& mesh, const AssetPose& pose,
                                        const internal::Matrix4& model) const;

    void createTexture();
    void createEnvironmentPrefilter();
    void createComputeSkinningResources();

    void recordComputeSkinningMesh(const RenderContext& context, std::uint32_t meshKey,
                                   rhi::ICommandRecorder* recorder = nullptr,
                                   const std::vector<mesh::SkinningDispatch>* dispatches = nullptr);
    template <typename Pixels>
    void uploadTextureData(const Pixels& pixels, std::uint32_t width, std::uint32_t height, VkFormat format,
                           bool clampVertical, mesh::GpuTexture& texture, std::uint32_t mipLevels = 1,
                           TextureFilterSemantic semantic = TextureFilterSemantic::Linear, float alphaCutoff = 0,
                           const TextureImportSettings* importSettings = nullptr);
    void createUniformBuffers(bool referenceObjectRaster, float maximumSamplerLodBias);
    void createJointBuffers();
    void rebuildSceneBindings();
    void writeSceneDescriptors(const SceneDescriptorBindings::Sets& sets);
    [[nodiscard]] std::size_t totalMaterialCount() const noexcept { return inventory_.materials.size(); }
    void createGraphicsPipeline(const RenderContext& context);
    void destroyResources();

    void updateUniformBuffer(const SceneFrameData& frame);
    void updateClusteredLighting(const internal::Matrix4& view, const internal::Matrix4& projection);
    void rebuildSceneInstances(const SceneFrameData& frame);

    void prepareObjectShadows();
    void recordObjectShadows(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                             rhi::ICommandRecorder& commands);
    void recordShadowDraws(const RenderContext& context, std::uint32_t firstCascade = 0,
                           std::uint32_t cascadeCount = mesh::kShadowCascadeCount,
                           const SceneInstanceSnapshot* snapshot = nullptr,
                           rhi::ICommandRecorder* recordingCommands = nullptr,
                           const ObjectShadowPage* objectPage = nullptr);

    enum class MainStage { All, Opaque, Transparent };
    void recordMainDraws(const RenderContext& context, MainStage stage, const SceneInstanceSnapshot* snapshot,
                         std::size_t firstTransparent = 0,
                         std::size_t transparentCount = static_cast<std::size_t>(-1),
                         rhi::ICommandRecorder* recordingCommands = nullptr,
                         SceneSubmissionCounters* recordingCounters = nullptr, bool projectedHistoryLayer = false);
    rhi::RenderPassBeginDesc mainPassDescription(const RenderContext& context) const;
    void drawPrimitive(rhi::ICommandRecorder& commands, const LoadedAsset& mesh, const AssetPrimitive& primitive,
                       const std::uint32_t firstIndexOffset, std::uint32_t instanceCount,
                       std::uint32_t firstInstance, std::uint32_t textureBase, std::size_t globalMaterialBase,
                       SceneSubmissionCounters* counters, const SceneInstanceSnapshot& snapshot,
                       bool snapshotSurfaceOverlay = false, bool allowConservative = false,
                       bool projectedHistoryLayer = false);
    void buildSceneState();
    void publishInstanceSnapshot(const SceneFrameData&, SceneOcclusionPass::Output);
    RecordingBufferSet prepareRecordingBuffers(SceneOcclusionPass::Output);
};

} // namespace azurerender

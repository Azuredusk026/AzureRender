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
#include "render/LightBuffer.hpp"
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
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "render/scene_passes/SceneMotionPass.hpp"
#include "render/scene_passes/SceneOcclusionPass.hpp"
#include "render/scene_passes/ScenePipelineResources.hpp"
#include "render/scene_passes/ScenePlaybackBridge.hpp"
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

class IrradianceClipmapGpu;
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
    bool prepareLoad(const RenderContext& context,double budgetMs) override;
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
    void registerStagePasses(RenderFeatureStage,RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void onUnload(const RenderContext& context) override;
    void appendHudText(std::ostringstream& text) const override;
    [[nodiscard]] const RendererSceneState* sceneState() const noexcept override;
    void onAnimationKey(int key, int action) override;
    void restartPlayback() override;
    void setPlaybackPlaying(bool playing) override;
    void appendCaptureManifestFields(std::ostream& json) const override;

private:
    void declareGeometryInputs(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&);
    void declareOpaquePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&);
    struct ReferenceVisibility;
    struct DepthCommands;
    struct MainCounters;
    std::optional<CharacterResource> declareCulling(RenderGraph&, const RenderContext&, const SceneInstanceSnapshot&);
    ReferenceVisibility declareReferenceDepth(RenderGraph&, const CharacterGeometryBindings&,
                                              std::optional<CharacterResource> objectAtlas);
    DepthCommands declareDepthCommands(RenderGraph&, const SceneGraphResources&, const CharacterGeometryBindings&,
                                       CharacterResource radiance, const std::shared_ptr<MainCounters>&);
    RenderGraph::PassId declareMaterialDraws(RenderGraph&, const CharacterGeometryBindings&,
                                              const std::shared_ptr<MainCounters>&);
    void finishMaterialDraws(const RenderContext&, rhi::ICommandRecorder&);
    friend class CharacterShadowFeature;
    CharacterShadowFeature shadowFeature_{*this};
    friend class CharacterOutlineFeature;
    CharacterOutlineFeature outlineFeature_{*this};
    friend class CharacterReflectionFeature;
    CharacterReflectionFeature reflectionFeature_{*this};
    void declareMotionInputs(RenderGraph&,RenderGraph::PassId,const RenderContext&,const CharacterGeometryBindings&,std::optional<CharacterResource>) const;
    void invalidateTemporalHistory() noexcept;
    void initializeMotion(const RenderContext&);
    void prepareMotion();
    void prepareTemporalFrame(const SceneFrameData&);
    std::uint32_t materialFeaturesForFrame(const AssetMaterial&) const noexcept;
    bool temporalMaterialSamplesActive() const noexcept;
    void releaseGraphicsPipelines() noexcept;
    struct PipelineBuild;
    static SceneReferenceDepthPass::Demand referenceDemand(const RenderContext&);
    void populateGraphicsPipelines(const RenderContext&, ScenePipelineResources::View&);
    void createOpaquePipelines(const PipelineBuild&);
    void createSnapshotDepthPipelines(const PipelineBuild&);
    void createOutlinePipelines(const PipelineBuild&, const rhi::GraphicsPipelineDesc&);
    void createViewPipelines(const PipelineBuild&, const rhi::GraphicsPipelineDesc&);
    bool referenceCameraPrepared_=false,referenceProjectedSurface_=false;
    std::optional<PreparedReferenceCameraView> referenceCamera_;
    SceneReferenceDepthPass referencePass_;
    rhi::GpuImage referenceObjectIdFallback_{};
    VkImageView referenceObjectIdFallbackView_{};
    SceneDescriptorBindings sceneBindings_;
    std::unique_ptr<PlanarReflectionGpu> planar_;
    std::optional<std::size_t> planarIndex_;
    PlanarSourceSelection planarSources_;
    std::optional<PlanarReflectionView> planarView_;
    void prepareLocalTransport(const SceneFrameData& frame);
    std::shared_ptr<const PlanarReflectionGpu::Draws> freezeReflectionDraws(std::size_t slot) const;
    ScenePipelineResources graphics_;
    SceneMaterialSampling sampling_;
    VkPipeline hairIntegralPipeline(const AssetMaterial&,bool mirrored,bool snapshot) const;
    VkSampleCountFlagBits rasterizationSamples_=VK_SAMPLE_COUNT_1_BIT;
    std::array<float,2> samplingJitter_{};
    std::uint64_t temporalSceneGeneration_=1;
    bool faceSdfPrepared_=false,platformPrepared_=false;
    SceneShadowBinding shadowBinding() const noexcept {
        return {shadowImageView_, shadowSampler_, shadowCascadeResolution_, activeShadowCascades_};
    }
    void initializeLoad(const RenderContext& context, bool blocking);
    void bindLoadContext(const RenderContext&);
    void preparePreview(LoadedAsset& primary, const std::string& resolvedAssetPath);
    std::size_t prepareMeshes(const RenderContext&, const scene::ResourceLayout&, SceneMaterialCache&, bool blocking);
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
    bool loadInitialized_=false;
    SceneDiagnostics::LoadTimings loadTimings_;
    std::uint64_t decodedMaterialPixelBytes_=0;
    static constexpr std::size_t kMaxFramesInFlight = 2;
    static constexpr std::uint32_t kClusterGridX = 16;
    static constexpr std::uint32_t kClusterGridY = 9;
    static constexpr std::uint32_t kClusterGridZ = 24;
    static constexpr std::uint32_t kMaxSceneLights = 128;
    static constexpr std::uint32_t kShadowCascadeCount = 4;
    static constexpr VkDeviceSize kMaxClusterLightIndices =
        static_cast<VkDeviceSize>(kClusterGridX)
        * kClusterGridY * kClusterGridZ * kMaxSceneLights * ClusteredLightGrid::kReceiverRangeCount;
    static constexpr std::uint32_t kEnvironmentMipLevels = 7;
    static constexpr std::uint32_t kIblPrefilterSamples = 32;
    // Indexed textures start with environment and toon ramp. Depth images
    // use an independent binding with a shared filtering sampler.
    static constexpr std::uint32_t kTextureBindingLayoutVersion = 1;
    static constexpr std::uint32_t kSharedTextureSlots = SceneMaterialTable::sharedSlots;
    static constexpr std::uint32_t kMaterialTextureSlots = SceneMaterialTable::materialSlots;
    static constexpr std::uint32_t kMaterialColorAttachmentCount = 2;
    static constexpr std::uint32_t kAssetVertexWordCount = 27;

    struct GpuTexture {
        rhi::GpuImage image;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
    };

    struct IblPrefilterPushConstants {
        float roughness = 0.0F;
        std::uint32_t sampleCount = kIblPrefilterSamples;
    };
    static_assert(sizeof(IblPrefilterPushConstants) == 8);

    using GpuMaterial = SceneMaterialTable::Bindings;

    void createScreenReflectionResources(const RenderContext&);
    void destroyScreenReflectionResources();
    void destroyReflectionHistoryResources();
    void createReflectionMotionResources(const RenderContext&);
    void createProjectedHistoryLayer(const RenderContext&);
    void destroyProjectedHistoryLayer() noexcept;
    rhi::RenderPassBeginDesc projectedHistoryLayerBegin(const RenderContext&) const;
    bool screenReflectionTemporalPrepared() const noexcept{return reflectionReprojection_||projectedReflectionHistoryPrepared_;}
    bool reflectionHistoryAvailable(unsigned slot) const noexcept;
    void recordScreenReflection(rhi::ICommandRecorder&,unsigned,const ReflectionTraceInputs&,const ReflectionTraceView&,const ScreenSpaceReflectionSettings&);
    VkFramebuffer reflectionMotionFramebuffer(unsigned slot) const;
    void publishScreenReflectionOutput(unsigned frame);
    bool screenReflectionPrepared() const noexcept{return screenReflections_||projectedReflections_;}
    ReflectionFilterOutput screenReflectionOutput(unsigned slot) const;
    const char* screenReflectionProducer(unsigned slot) const;
    std::string screenReflectionFallback(unsigned slot) const;
    std::unique_ptr<ScreenReflectionGpu> screenReflections_;
    std::unique_ptr<ProjectedScreenReflectionGpu> projectedReflections_;
    ScreenSpaceReflectionAlgorithm reflectionAlgorithmRequest_=ScreenSpaceReflectionAlgorithm::Linear;
    std::string reflectionFallbackReason_;
    std::unique_ptr<ReflectionReprojectionGpu> reflectionReprojection_;
    bool projectedReflectionHistoryPrepared_=false;
    std::unique_ptr<MotionVectorTarget> reflectionOwnedMotion_;
    SceneMotionPass motion_;
    std::array<VkFramebuffer,kMaxFramesInFlight> reflectionMotionFramebuffers_{};
    std::array<GpuTexture,kMaxFramesInFlight> projectedHistoryLayer_{};
    std::array<VkFramebuffer,kMaxFramesInFlight> projectedHistoryLayerFrames_{};
    VkRenderPass projectedHistoryLayerPass_{};
    // [depth comparison][vertex color stream][facing]
    std::array<bool,kMaxFramesInFlight> reflectionHistoryValid_{};
    std::optional<unsigned> reflectionPendingSlot_;
    std::optional<ReflectionTraceView> reflectionPendingView_;
    ReflectionTraceView reflectionHistoryView_{};
    std::array<float,2> reflectionPendingJitterUv_{},reflectionHistoryJitterUv_{};
    std::array<std::array<float,2>,kMaxFramesInFlight> reflectionMotionUvOffsets_{};
    std::array<std::uint64_t,kMaxFramesInFlight> reflectionInputSubmissions_{};
    std::uint64_t reflectionHistorySubmission_=0;
    unsigned reflectionHistorySlot_=0;
    std::string reflectionHistoryPreparation_;
    rhi::GpuImage reflectionFallback_{};VkImageView reflectionFallbackView_{};
    std::string reflectionPreparation_;
    std::array<bool,kMaxFramesInFlight> reflectionDescriptorPublished_{},reflectionActive_{},reflectionShadingActive_{};
    std::array<ReflectionTraceView,kMaxFramesInFlight> reflectionViews_{};
    std::array<ScreenSpaceReflectionSettings,kMaxFramesInFlight> reflectionSettings_{};
    VkFormat reflectionSurfaceFormat_=VK_FORMAT_R32_SFLOAT;
    std::array<GpuTexture,kMaxFramesInFlight> overlaySceneDepth_;
    std::unique_ptr<SceneMultisampling> snapshotMultisampling_;
    VkRenderPass snapshotPass() const {return snapshotMultisampling_?snapshotMultisampling_->renderPass():overlayDepthPass_;}
    VkFramebuffer snapshotFramebuffer(std::uint32_t slot) const {return snapshotMultisampling_?snapshotMultisampling_->framebuffer(slot):overlayDepthFramebuffers_.at(slot);}
    std::array<GpuTexture,kMaxFramesInFlight> opaqueSceneColor_;
    std::array<rhi::GpuImage,kMaxFramesInFlight> overlayDepthAttachments_;
    std::array<VkImageView,kMaxFramesInFlight> overlayDepthViews_{};
    std::array<VkFramebuffer,kMaxFramesInFlight> overlayDepthFramebuffers_{};
    VkRenderPass overlayDepthPass_=VK_NULL_HANDLE;
    bool singlePassOpaquePrepared_=false;
    bool singlePassOpaqueActive_=false;
    VkFormat singlePassNormalFormat_=VK_FORMAT_R8G8B8A8_UNORM;
    std::array<GpuTexture,kMaxFramesInFlight> singlePassNormal_;
    std::array<GpuTexture,kMaxFramesInFlight> singlePassSsrResponse_;
    std::array<GpuTexture,kMaxFramesInFlight> singlePassSsrAmbient_;
    VkDescriptorSetLayout opaqueSsrResolveLayout_=VK_NULL_HANDLE;
    VkDescriptorPool opaqueSsrResolvePool_=VK_NULL_HANDLE;
    std::array<VkDescriptorSet,kMaxFramesInFlight> opaqueSsrResolveSets_{};
    std::uint32_t snapshotColorAttachmentCount() const noexcept {
        return surfaceRadiance_ ? 6U : (singlePassOpaquePrepared_ ? 5U : 2U);
    }
    void createOpaqueSsrResolveDescriptors();
    void writeOpaqueSsrResolveDescriptors();
    void destroyOpaqueSsrResolveDescriptors() noexcept;
    void recordSinglePassOpaqueResolve(const RenderContext& context,const SceneInstanceSnapshot& snapshot,
        rhi::ICommandRecorder& commands,SceneSubmissionCounters* counters);
    std::array<GpuTexture,kMaxFramesInFlight> outlineMasks_;
    std::array<VkFramebuffer,kMaxFramesInFlight> outlineMaskFramebuffers_{};
    VkRenderPass outlineMaskPass_=VK_NULL_HANDLE;
    VkExtent2D outlineMaskViewExtent_{};
    std::uint32_t outlineMaskMaxDimension_=0;
    void prepareOutlineMaskResources(const std::vector<std::vector<float>>& opacities,RecordingBufferSet& buffers);
    void recordOutlineMask(const RenderContext& context,const SceneInstanceSnapshot& snapshot,rhi::ICommandRecorder& commands);
    void configureOcclusionExtent(const RenderContext&);
    void createSnapshotAttachments(const RenderContext&);
    void releaseSnapshotAttachments();
    void createOverlayDepth(const RenderContext& context);
    void destroyOverlayDepth();
    void recordOverlayDepth(const RenderContext& context, const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands);
    void recordSurfaceOverlays(const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands,
        SceneSurfaceOverlays::Target target, SceneSubmissionCounters* counters = nullptr);
    enum class DepthCoverageMode {SnapshotDepth,SnapshotColor,SnapshotPrefill,MainPrefill,RadianceValidation,ReferenceDepth};
    void recordDepthCoverage(const RenderContext& context,const SceneInstanceSnapshot& snapshot,
        rhi::ICommandRecorder& commands,DepthCoverageMode mode,SceneSubmissionCounters* counters=nullptr);
    enum class OutlineShellPass {Color,SnapshotDepth,ReferenceDepth};
    void recordOutlineShells(const RenderContext& context,const SceneInstanceSnapshot& snapshot,
        rhi::ICommandRecorder& commands,const std::vector<scene::InstanceSpan>& spans,OutlineShellPass pass,
        SceneSubmissionCounters* counters=nullptr,
        std::optional<std::size_t> spanIndex=std::nullopt);
    struct MaterialPushConstants {
        float alphaCutoff = 0.5F;
        std::uint32_t alphaMode = 0;
        float emissiveStrength = 0.0F;
        float showcasePlatform = 0.0F;
        std::array<float, 4> aoColor{1.0F, 1.0F, 1.0F, 0.0F};
        std::array<float, 4> lamShadowColor{1.0F, 1.0F, 1.0F, 0.0F};
        std::array<float, 4> matcapColor{1.0F, 1.0F, 1.0F, 0.0F};
        std::array<float, 4> hairParameters{64.0F, 0.15F, 4.0F, 0.0F};
        std::array<float, 4> styleParameters{1.0F, 1.0F, 1.0F, 1.0F};
        std::array<float, 4> featureParameters{1.0F, 1.0F, 1.0F, 1.0F};
        std::uint32_t materialClass = 0;
        std::uint32_t materialFeatures = 0;
        std::uint32_t materialProfileVersion = 1;
        std::uint32_t padding = 0;
    };
    static_assert(sizeof(MaterialPushConstants) == 128);
    static_assert(offsetof(MaterialPushConstants,hairParameters)==64);

    struct MorphPushConstants {
        // Projected mesh programs consume word one as output-pixel sampling
        // scale. Their morph weights come from the instance records.
        std::array<float, 2> weights{{0.0F, 0.0F}};
        // Bindless mode: the draw's first material slot in the global texture
        // array. Ignored by the fixed-table shaders.
        std::uint32_t textureBaseIndex = 0;
        float nodeOpacity = 1.0F;
        std::array<float, 16> gizmoTransform{
            1.0F, 0.0F, 0.0F, 0.0F,
            0.0F, 1.0F, 0.0F, 0.0F,
            0.0F, 0.0F, 1.0F, 0.0F,
            0.0F, 0.0F, 0.0F, 1.0F,
        };
    };
    static_assert(sizeof(MorphPushConstants) == 80);
    static_assert(offsetof(MorphPushConstants, nodeOpacity) == 12);
    static_assert(offsetof(MorphPushConstants, gizmoTransform) == 16);

    struct UniformBufferObject {
        std::array<float, 4> cameraPosition{};
        std::array<float, 4> cameraForward{};
        std::array<float, 4> clusterGrid{};
        std::array<float, 4> clusterDepth{};
        std::array<float, 4> clusterLighting{};
        std::array<float, 4> cascadeSplits{};
        std::array<float, 4> renderingParameters{};
        std::array<float, 4> showcaseParameters{};
        std::array<float, 4> qaParameters{};
        std::array<float, 4> faceLightDirection{};
        std::array<float, 4> faceSdfParameters{};
        std::array<float, 4> faceSdfShadowColor{};
        std::array<float, 4> mainLightDirection{};
        std::array<float, 4> cascadeDepthRanges{};
        std::array<float, 4> skyRight{},skyUp{},skyForward{},skyColor{},skyParameters{};
        std::array<float, 4> probeCenter{},probeHalfExtents{},probeCapture{},probeParameters{};
        std::array<float,4> irradianceOriginSpacing{},irradianceDimensionsEnabled{},irradianceParameters{};
        // xyz: view basis; w: current shading jitter in output pixels, X/Y.
        std::array<float,4> cameraRight{},cameraUp{};
        std::array<float,16> screenReflectionWorldToClip{};
        std::array<float,4> screenReflectionTrace{},screenReflectionQuality{};
        std::array<float,4> nprDirectionBias{},nprGainFloor{},nprAmbientColor{},nprComposition{},nprMainRadiance{},nprLightingParameters{};
        std::array<float,4> cascadeWorldDiameters{};
        std::array<float,4> unlitTimeExposure{},unlitColorGain{};
        ReferenceRasterProjectionParameters referenceCamera;
        PlanarParameters planar;
    };
    static_assert(offsetof(UniformBufferObject, planar) == 50 * 16);
    static_assert(sizeof(UniformBufferObject) == 55 * 16);
    UniformBufferObject staticCamera_{};
    StaticSnapshotReuse<kMaxFramesInFlight> staticDraws_;
    bool staticOpaqueDeclared_ = false;
    bool prepareStaticDraws(const RenderContext&, std::uint64_t previous);

    static_assert(offsetof(UniformBufferObject,referenceCamera)==43*16);
    static_assert(offsetof(UniformBufferObject,referenceCamera)+offsetof(ReferenceRasterProjectionParameters,control)==48*16);
    static_assert(offsetof(UniformBufferObject,unlitTimeExposure)==41*16);
    static_assert(offsetof(UniformBufferObject,unlitColorGain)==42*16);
    static_assert(offsetof(UniformBufferObject,cascadeWorldDiameters)==40*16);
    static_assert(offsetof(UniformBufferObject,nprDirectionBias)==34*16);
    static_assert(offsetof(UniformBufferObject,nprLightingParameters)==39*16);
    static_assert(offsetof(UniformBufferObject,screenReflectionWorldToClip)==28*16);
    static_assert(offsetof(UniformBufferObject,screenReflectionTrace)==32*16);
    static_assert(offsetof(UniformBufferObject,screenReflectionQuality)==33*16);
    static_assert(offsetof(UniformBufferObject,cameraRight)==26*16);
    static_assert(offsetof(UniformBufferObject,cameraUp)==27*16);

    // Per-instance transforms uploaded to the instance storage buffer. The
    // host computes them with the same matrix helpers as the single-model
    // path, so one instance reproduces the original values bit for bit.
    using InstanceGpuData=SceneInstanceGpuData;
    static_assert(sizeof(InstanceGpuData) == 496);

    using SkinningPushConstants = SkinningBatch;

    // Engine-owned allocator borrowed for the renderer's lifetime.
    rhi::IGpuAllocator* allocator_ = nullptr;
    // Resource creation and recording backend borrowed for the lifetime.
    const bool localLighting_;
    std::unique_ptr<rhi::VulkanLocalReadPass> localPass_;
    void recordLocalLighting(const RenderContext&, rhi::ICommandRecorder&, const rhi::VulkanLocalReadPass::Draw&);
    rhi::IRhi* rhi_ = nullptr;
    // Global texture array path, enabled when the device offers descriptor
    // indexing. False keeps the per-material fixed descriptor tables.
    bool bindlessTextures_ = false;
    bool computeIblEnabled_ = false;
    bool computeSkinningEnabled_ = false;
    std::string shaderDirectory_;
    std::string rampAtlasPath_;
    SceneEnvironmentSource environmentSource_;
    const RenderSettings* renderSettings_ = nullptr;
    RenderSettings frameRenderSettings_;
    std::array<std::unique_ptr<GpuCullingResources>, kMaxFramesInFlight> gpuCullingFrames_;
    std::array<std::size_t, kMaxFramesInFlight> gpuCullingCapacities_{};
    std::vector<std::size_t> indirectInstanceOffsets_;
    std::vector<std::size_t> transparentIndexOffsets_;
    bool transparentDrawsPrepared_ = false;
    std::vector<std::vector<const AssetPrimitive*>> transparentPrimitivesByMesh_;
    std::vector<TransparentTopology> transparentTopologies_;
    std::unique_ptr<GpuTransparentIndexSort> gpuTransparentSort_;
    std::array<std::optional<GpuTransparentIndexSort::Ticket>,kMaxFramesInFlight> gpuTransparentTickets_{};
    std::vector<GpuTransparentSortInstance> gpuTransparentInstances_;
    bool gpuTransparentAttempted_=false;
    std::string gpuTransparentFallback_;
    bool prepareGpuTransparentIndices(std::size_t,const internal::Vector3&);
    std::vector<internal::Matrix4> conservativeClipMatrices_;
    SceneOcclusionPass occlusion_;
    SceneRadianceSelection radianceSelection_;

    SceneOcclusionPass::Attachments occlusionAttachments(const RenderContext&) const;
    bool mainDepthSplitActive(const RenderContext&) const;
    RecordingWorkerPool* preparationWorkers_=nullptr;
    bool surfaceRadianceCapable_=false;
    std::unique_ptr<SurfaceRadianceCache> surfaceRadiance_;
    bool opaqueRadianceCapable_ = false;
    bool opaqueRadianceActive_ = false;
    std::unique_ptr<OpaqueRadianceCache> opaqueRadiance_;
    bool shadowHistoryCapable_=false,shadowHistoryRecorded_=false;
    std::unique_ptr<ShadowHistoryCache> shadowHistory_;
    std::array<rhi::GpuBuffer,kMaxFramesInFlight> shadowHistoryInputs_{};
    std::array<bool,kMaxFramesInFlight> shadowHistoryStatisticsValid_{};
    std::optional<ShadowHistoryCache::Ticket> shadowHistoryClear_;
    ShadowHistoryViewIdentity shadowHistoryView_;
    std::optional<unsigned> shadowHistorySubmittedSlot_;
    std::uint64_t shadowHistorySubmission_=0,shadowHistoryEligible_=0,shadowHistoryRequests_=0,shadowHistoryHits_=0;
    struct ShadowHistoryCaster {scene::AxisAlignedBounds bounds{};bool dynamic=false;};
    std::vector<ShadowHistoryCaster> shadowHistoryCasters_;
    void initializeShadowHistory(const RenderContext&);
    void destroyShadowHistory()noexcept;
    void prepareShadowHistory();
    void recordShadowHistoryReady(rhi::ICommandRecorder&,unsigned);
    void recordShadowHistoryReadback(rhi::ICommandRecorder&,unsigned);
    void commitShadowHistory(std::uint64_t)noexcept;
    void cancelShadowHistory()noexcept;
    TransparentTopologyWorkspace transparencyScratch_;
    std::shared_ptr<const SceneInstanceSnapshot> instanceSnapshot_;
    std::shared_ptr<const MaterialOriginInstances> materialOriginInstances_;
    std::vector<std::vector<std::uint32_t>> materialOriginNodes_;
    std::uint32_t materialOriginFirstInstance(const AssetMaterial& material,
        const SceneInstanceSnapshot* snapshot,std::uint32_t first,std::uint32_t count) const;
    void prepareTransparentIndices();
    bool gpuCullingEnabled_ = false;
    bool visibilityPrototype_ = false;
    bool multiDrawIndirect_ = false;
    std::uint32_t maxDrawIndirectCount_ = 1;
    // Engine-owned shadow map sampled by the material descriptor sets.
    VkImageView shadowImageView_ = VK_NULL_HANDLE;
    VkSampler shadowSampler_ = VK_NULL_HANDLE;
    std::array<std::unique_ptr<ShadowTileBounds>,kMaxFramesInFlight> shadowBounds_;
    std::unique_ptr<ObjectShadowAtlas> objectShadowAtlas_;
    std::array<VkImageView,kMaxFramesInFlight> objectShadowBoundViews_{};
    std::array<std::optional<bool>,kMaxFramesInFlight> referenceMaterialVisibilityBound_{};
    bool objectShadowPrepared_=false;
    unsigned objectShadowMaxDimension_=0;
    std::vector<ObjectShadowPage> objectShadowPages_;

    // Mesh keys index the same sequence in ResourceLayout, SceneMeshStore and
    // SceneMaterialTable. Slot zero also supplies the preview and playback UI.
    // The vector is sized once before preparation. Recording borrows stable slots.
    std::vector<LoadedAsset> sceneMeshes_{1};
    [[nodiscard]] std::uint32_t meshResourceCount() const noexcept {
        return static_cast<std::uint32_t>(sceneMeshes_.size());
    }
    std::vector<JointBounds> jointBounds_;
    struct CachedMeshFrameInfo {
        scene::AxisAlignedBounds staticBounds{};
        float displacementMargin = 0.0F;
        bool hasFaceSdf = false;
        bool hasFaceFrame = false;
    };
    std::vector<CachedMeshFrameInfo> cachedMeshFrameInfo_;
    std::array<float, 2> cachedStaticMorphWeights_{0.0F, 0.0F};
    std::vector<std::size_t> cachedNodeMeshKeys_;
    std::vector<std::size_t> cachedNodeOrder_;
    std::vector<std::uint8_t> cachedNodeVisibility_;
    bool cachedNodeLayoutValid_ = false;
    bool transparentMeshCacheValid_ = false;
    std::vector<std::size_t> transparentIndexCountByMesh_;
    void ensureCachedMeshFrameInfo(const std::array<float, 2>& morphWeights);
    std::optional<std::uint32_t> faceSdfHeadNode_;
    // Scene content snapshot from onLoad; nodes drive instance building.
    scene::SceneDescription scene_;
    scene::SceneTransformCache sceneTransforms_;
    std::unordered_map<std::string,std::size_t> loadedResourceMeshKeys_;
    bool sceneWorldCoordinates_ = false;
    // Normalized bind-pose head basis. Imported joint axes are not guaranteed
    // to match the model's semantic left/up/forward axes, so runtime lighting
    // uses the current head rotation relative to this reference basis.
    std::array<float, 9> faceSdfBindBasis_{
        1.0F, 0.0F, 0.0F,
        0.0F, 1.0F, 0.0F,
        0.0F, 0.0F, 1.0F,
    };
    SceneMaterialTable materialTable_;
    std::unique_ptr<ImmutableBytePool> materialPixelPool_;
    std::unique_ptr<OutlineProjectionResources> outlineProjection_;
    bool outlineProjectionEnabled_=false;
    GpuTexture environmentTexture_;
    std::unique_ptr<EnvironmentCubeTexture> reflectionProbeTexture_;
    std::unique_ptr<OctahedralEnvironmentGpu> probeFieldTexture_;
    rhi::GpuBuffer probeFieldBuffer_;
    bool probeFieldActive_=false;
    IrradianceVolume irradianceVolume_;
    struct GridVariant {
        std::array<float,3> origin;
        float spacing;
        std::array<std::uint32_t,3> dimensions;
        IrradianceBasis basis;
        std::vector<std::array<float,4>> rows;
    };
    std::vector<GridVariant> irradianceVariants_;
    std::vector<rhi::GpuBuffer> irradianceFrameBuffers_;
    std::unique_ptr<SceneIndirectLight> indirectLight_;
    VkDeviceSize indirectLightOffset_ = 0;
    std::vector<std::size_t> irradianceFrameSelections_;
    std::optional<std::size_t> activeIrradianceVariant_;
    const GridVariant* updateIrradianceVariant(std::size_t frame);
    struct ViewFogFeature;
    std::unique_ptr<ViewFogFeature> viewFog_;
    std::unique_ptr<IrradianceClipmapGpu> irradianceClipmap_;
    bool irradianceClipmapActive_=false;
    std::array<std::uint32_t,3> irradianceClipmapDimensions_{1,1,1};
    rhi::GpuBuffer irradianceBuffer_;
    VkDeviceSize irradianceBufferBudget_=0;
    GpuTexture toonRampTexture_;
    VkImageView environmentBaseMipView_ = VK_NULL_HANDLE;
    std::vector<VkImageView> environmentPrefilterViews_;
    VkDescriptorSetLayout iblPrefilterSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool iblPrefilterPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> iblPrefilterSets_;
    VkPipelineLayout iblPrefilterPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline iblPrefilterPipeline_ = VK_NULL_HANDLE;
    std::vector<rhi::GpuBuffer> uniformBuffers_;
    // Immutable material table. Owned from load through retirement at unload.
    rhi::GpuBuffer materialSurfaceProfiles_;
    std::vector<rhi::GpuBuffer> jointBuffers_;
    rhi::GpuBuffer morphTargetBuffer_;
    std::array<rhi::GpuBuffer,kMaxFramesInFlight> morphWeightBuffers_{};
    std::vector<MorphGpuMesh> morphGpuMeshes_;
    std::vector<rhi::GpuBuffer> oitIndexBuffers_;
    std::vector<rhi::GpuBuffer> instanceBuffers_;
    std::vector<rhi::GpuBuffer> lightBuffers_;
    std::vector<rhi::GpuBuffer> clusterHeaderBuffers_;
    std::vector<rhi::GpuBuffer> clusterIndexBuffers_;
    LightBuffer frameLights_;
    std::unique_ptr<ClusteredLightGrid> clusteredLightGrid_;
    std::vector<RenderLightGpu> packedLights_;
    bool clusteredLightingReported_ = false;
    std::uint32_t instanceCapacity_ = 0;
    std::uint32_t qaInstanceCount_ = 1;
    std::optional<SceneMeshStore> meshes_;
    std::vector<rhi::GpuBuffer> skinnedVertexBuffers_;
    struct SkinningOutputTicket {std::uint32_t slot=0;std::uint64_t generation=0;};
    std::array<StaticSkinningOutputCache,kMaxFramesInFlight> staticSkinningOutputs_;
    SkinningOutputTicket skinningOutputTicket_{};
    std::mutex skinningRecordedMutex_;
    std::vector<SkinningOutputTicket> recordedSkinningOutputs_;
    void noteSkinningOutputRecorded(SkinningOutputTicket ticket);
    void commitSkinningOutputs(std::uint64_t submission) noexcept;
    void abandonSkinningOutputs() noexcept;
    VkDescriptorSetLayout skinningDescriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool skinningDescriptorPool_ = VK_NULL_HANDLE;
    VkPipelineLayout skinningPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline skinningPipeline_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> skinningDescriptorSets_;
    std::uint32_t shadowCascadeResolution_ = 1024;
    std::uint32_t activeShadowCascades_ = kShadowCascadeCount;
    void recordOrderedStencil(const SceneInstanceSnapshot&, rhi::ICommandRecorder&,
                              SceneSubmissionCounters*, bool early);
    SceneSurfaceOverlays surfaceOverlays_;

    // Per-frame state.
    std::size_t currentFrame_ = 0;
    ScenePlaybackBridge playback_;
    std::array<float, 3> cameraPosition_{0.0F, 0.0F, 0.0F};
    std::array<float, 3> cameraTarget_{0.0F, 0.0F, 0.0F};
    float rotationAngle_ = 0.0F;
    std::int32_t selectedPrimitiveIndex_ = -1;
    std::array<float, 3> gizmoTranslation_{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gizmoRotation_{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gizmoScale_{1.0F, 1.0F, 1.0F};
    bool gizmoActive_ = false;
    std::uint32_t qaIsolationMode_ = 0;
    std::uint32_t qaEffectMode_ = 0;
    bool qaEffectEnabled_ = true;
    bool qaHarnessEnabled_ = false;
    std::array<float, 16> currentModel_{};
    // Frame camera and light matrices, kept so rebuildSceneInstances can
    // compose per-instance matrices with identical operation order.
    std::array<float, 16> viewMatrix_{};
    std::array<float, 16> projectionMatrix_{};
    std::array<float, 16> samplingProjectionMatrix_{};
    std::array<std::array<float, 16>, kShadowCascadeCount>
        cascadeLightViewProjections_{};
    std::array<float, kShadowCascadeCount> cascadeSplits_{};
    // Bind-pose contact pivot estimated from the lowest character vertices.
    // X/Z define both the turntable axis and showcase-platform centre.
    std::array<float, 3> footPivot_{0.0F, 0.0F, 0.0F};
    // Per-frame scene instances and the frustum-culled visible subset. The
    // default asset scene contributes one instance; the draw loops consume
    // the visible list.
    std::vector<scene::SceneInstance> sceneInstances_;
    std::vector<const scene::SceneInstance*> visibleInstances_;
    struct InstancePose {
        std::shared_ptr<const AssetPose> pose;
        std::uint32_t meshKey = 0, jointBase = 0, vertexBase = 0;
        std::array<float, 2> morph{};
        std::uint32_t morphWeightBase=0;
    };
    std::vector<InstancePose> instancePoses_;
    // Loaded bind poses are shared immutable inputs. Animated or edited poses
    // own separate values, while every instance retains its model and GPU slice.
    std::vector<std::shared_ptr<const AssetPose>> loadedBindPoses_;
    std::vector<PreparedAssetAnimations> loadedAnimations_;
    std::size_t bindPoseCachedCopies_ = 0, bindPoseSharedInstances_ = 0;
    struct SkinningDispatch { std::uint32_t meshKey; SkinningPushConstants parameters; };
    std::vector<SkinningDispatch> skinningDispatches_;
    std::vector<NodeAnimationFrame> animationFrames_;
    std::uint32_t jointCapacity_ = 0, vertexCapacity_ = 0;
    void ensureInstanceCapacity();
    internal::Vector3 frameCharacterLight_{0,1,0};
    void prepareInstancePoses();
    std::array<float,4> instanceFaceLight(const LoadedAsset& mesh, const AssetPose& pose, const internal::Matrix4& model) const;
    internal::Matrix4 instanceFaceFrame(const LoadedAsset& mesh,const AssetPose& pose,const internal::Matrix4& model) const;
    // Per-resource visible span: (meshKey, firstSlot, count) in the
    // instance buffer's visible order.
    std::vector<scene::InstanceSpan> visibleSpansByMeshKey_;
    std::vector<std::uint8_t> instanceShadowCascadeMasks_;
    std::uint64_t cachedSceneLayoutGeneration_ = 0;
    scene::FrustumPlanes viewFrustum_;
    std::array<scene::FrustumPlanes, kShadowCascadeCount>
        shadowCascadeFrusta_{};
    bool cullingEnabled_ = true;
    RendererSceneState state_;

    // Resource creation.
    void createTexture();
    void createEnvironmentPrefilter();
    void createComputeSkinningResources();
    void recordComputeSkinning(const RenderContext& context);
    void recordComputeSkinningMesh(
        const RenderContext& context,
        std::uint32_t meshKey, rhi::ICommandRecorder* recorder = nullptr,
        const std::vector<SkinningDispatch>* dispatches = nullptr);
    template <typename Pixels>
    void uploadTextureData(
        const Pixels& pixels,
        std::uint32_t width,
        std::uint32_t height,
        VkFormat format,
        bool clampVertical,
        GpuTexture& texture,
        std::uint32_t mipLevels = 1,TextureFilterSemantic semantic=TextureFilterSemantic::Linear,float alphaCutoff=0,const TextureImportSettings* importSettings=nullptr);
    void createUniformBuffers(bool referenceObjectRaster,float maximumSamplerLodBias);
    void createJointBuffers();
    void rebuildSceneBindings();
    void writeSceneDescriptors(const SceneDescriptorBindings::Sets& sets);
    [[nodiscard]] std::size_t totalMaterialCount() const noexcept { return materialTable_.size(); }
    void createGraphicsPipeline(const RenderContext& context);
    void destroyResources();

    // Frame recording.
    void updateUniformBuffer(const SceneFrameData& frame);
    void updateClusteredLighting(const internal::Matrix4& view, const internal::Matrix4& projection);
    void rebuildSceneInstances();
    void recordShadowPass(const RenderContext& context);
    void prepareObjectShadows();
    void recordObjectShadows(const RenderContext& context,const SceneInstanceSnapshot& snapshot,rhi::ICommandRecorder& commands);
    void recordShadowDraws(const RenderContext& context,
        std::uint32_t firstCascade = 0, std::uint32_t cascadeCount = kShadowCascadeCount,
        const SceneInstanceSnapshot* snapshot = nullptr,
        rhi::ICommandRecorder* recordingCommands = nullptr,
        const ObjectShadowPage* objectPage = nullptr);
    void recordMainPass(const RenderContext& context);
    enum class MainStage { All, Opaque, Transparent };
    void recordMainDraws(const RenderContext& context, MainStage stage,
        const SceneInstanceSnapshot* snapshot,
        std::size_t firstTransparent = 0, std::size_t transparentCount = static_cast<std::size_t>(-1),
        rhi::ICommandRecorder* recordingCommands = nullptr, SceneSubmissionCounters* recordingCounters = nullptr,
        bool projectedHistoryLayer = false);
    rhi::RenderPassBeginDesc mainPassDescription(const RenderContext& context) const;
    void drawPrimitive(
        rhi::ICommandRecorder& commands,
        const LoadedAsset& mesh,
        const AssetPrimitive& primitive,
        const std::uint32_t firstIndexOffset,
        std::uint32_t instanceCount, std::uint32_t firstInstance,
        std::uint32_t textureBase, std::size_t globalMaterialBase,
        SceneSubmissionCounters* counters, const SceneInstanceSnapshot& snapshot,
        bool snapshotSurfaceOverlay = false, bool allowConservative = false,
        bool projectedHistoryLayer = false);
    void buildSceneState();
    void publishInstanceSnapshot(const SceneFrameData&, SceneOcclusionPass::Output);
    RecordingBufferSet prepareRecordingBuffers(SceneOcclusionPass::Output);
};

}  // namespace azurerender

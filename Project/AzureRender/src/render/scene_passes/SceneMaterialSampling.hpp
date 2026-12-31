#pragma once

#include "render/MaterialPipelinePolicy.hpp"
#include "render/scene_passes/SceneMaterialUv.hpp"
#include "render/scene_passes/SceneComputedMaterialView.hpp"
#include "rhi/Rhi.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
struct RenderContext;

// Owns the specialization families. A pipeline returned by create* is caller-owned;
// pipelines returned by selection routines are borrowed until reset().
class SceneMaterialSampling final {
public:
    using Sources = std::vector<const LoadedAsset*>;
    struct Setup {
        bool objectShadows, bindless, clipmap, probeField, referenceCamera;
        bool opaqueRadiance, surfaceRadiance, shadowHistory, singlePassOpaque;
        VkRenderPass overlay, validation, depthCopy;
        unsigned snapshotAttachments;
        std::size_t frameCount;
    };
    SceneMaterialSampling() = default;
    SceneMaterialSampling(const SceneMaterialSampling&) = delete;
    SceneMaterialSampling& operator=(const SceneMaterialSampling&) = delete;
    ~SceneMaterialSampling() { reset(); }

    // A material module also owns the lighting and coverage derivatives created
    // while building its pipelines. The sampling epoch outlives these leases.
    class Shader final {
    public:
        enum class Kind { Uv, Material };
        Shader(SceneMaterialSampling& owner, const std::string& path, Kind kind = Kind::Uv)
            : owner_(owner), kind_(kind), handle_(kind == Kind::Material
                  ? owner.createMaterialShaderModule(path) : owner.createUvShaderModule(path)) {}
        Shader(const Shader&) = delete;
        Shader& operator=(const Shader&) = delete;
        ~Shader() {
            if (kind_ == Kind::Material) owner_.destroyMaterialShaderModule(handle_);
            else owner_.destroyUvShaderModule(handle_);
        }
        [[nodiscard]] VkShaderModule get() const noexcept { return handle_; }

    private:
        SceneMaterialSampling& owner_;
        Kind kind_;
        VkShaderModule handle_;
    };

    void prepare(const RenderContext&, const Setup&, const Sources&);
    void reset() noexcept;
    void beginFrame(std::size_t slot, bool depthAvailable, const ComputedMaterialViewInputs& view, bool lit, bool radiance,
                    std::uint32_t isolation, std::uint32_t effect);
    void initializeHairIntegralPipelines(const RenderContext&,const rhi::GraphicsPipelineDesc&,const Sources&);
    void initializeMaterialClassPipelines(const RenderContext&,const rhi::GraphicsPipelineDesc&,
        const rhi::GraphicsPipelineDesc&,const std::string& vertexPath,const Sources&);
    VkPipeline lightingVariant(VkPipeline base) const;
    void prepareReadOnlyDepth(VkPipeline reference, const rhi::GraphicsPipelineDesc&, bool refraction);

    VkShaderModule createUvShaderModule(const std::string& path) { return materialUv_.createShader(path); }
    std::vector<char> readReferenceVertexProgram(const std::string& path) const { return materialUv_.readVertexProgram(path); }
    void destroyUvShaderModule(VkShaderModule);
    VkPipeline createMaterialUvGraphicsPipeline(const rhi::GraphicsPipelineDesc&);
    VkPipeline materialUvPipeline(const AssetMaterial& material, VkPipeline original) const {
        return materialUv_.select(material, original);
    }
    VkShaderModule createMaterialShaderModule(const std::string&);
    void destroyMaterialShaderModule(VkShaderModule);
    VkPipeline createMaterialGraphicsPipeline(const rhi::GraphicsPipelineDesc&);
    VkPipeline createMaterialDepthPipeline(const rhi::GraphicsPipelineDesc&);
    VkPipeline createCoverageGraphicsPipeline(const rhi::GraphicsPipelineDesc&,const std::string&);
    VkPipeline materialLightingPipeline(const AssetMaterial&,VkPipeline) const;
    VkPipeline ordinaryOpaquePipeline(const AssetMaterial&,bool mirrored,bool snapshot,float nodeOpacity) const noexcept;
    VkPipeline materialClassPipeline(const AssetMaterial&,bool mirrored,bool snapshot,float nodeOpacity=0) const noexcept;
    VkPipeline hairIntegralPipeline(const AssetMaterial&,bool mirrored,bool snapshot) const;

    bool needsUv() const noexcept { return materialUv_.needed(); }
    bool needsCoverage() const noexcept { return independentCoverageNeeded_; }
    bool needsEllipse() const noexcept { return ellipseCoverageNeeded_; }
    bool needsBlend() const noexcept { return lightingBlendNeeded_; }
    bool needsFallback() const noexcept { return lightingFallbackNeeded_; }
    bool needsDepthVariants() const noexcept {
        return materialDepthPoliciesNeeded_[1] || materialDepthPoliciesNeeded_[2] || materialDepthPoliciesNeeded_[3];
    }
    VkRenderPass renderPass() const noexcept { return defaultIsolationRenderPass_; }
    VkPipeline commitPipeline() const noexcept { return radianceCommitPipeline_; }
    VkPipeline copyPipeline() const noexcept { return radianceDepthCopyPipeline_; }
    const auto& ordinary() const noexcept { return ordinaryOpaquePipelines_; }
    const auto& snapshots() const noexcept { return ordinaryOpaqueSnapshotPipelines_; }
    const auto& classes() const noexcept { return materialClassPipelines_; }
    const auto& classFeatures() const noexcept { return materialClassFeatureSpecializations_; }
    const auto& integrals() const noexcept { return hairIntegralPipelines_; }
    const auto& integralSnapshots() const noexcept { return hairIntegralSnapshotPipelines_; }
    const auto& radiance() const noexcept { return ordinaryRadiancePipelines_; }
    const auto& radianceValidation() const noexcept { return ordinaryRadianceValidationPipelines_; }
    const auto& opaqueRadiance() const noexcept { return opaqueRadianceColor_; }
    const std::string* liveProgramDirectory() const noexcept { return shaderLease_ ? &shaderDirectory_ : nullptr; }
    const auto& isolation() const noexcept { return defaultIsolationPipelines_; }
    const auto& isolationFallback() const noexcept { return defaultIsolationFallback_; }
    SceneComputedMaterialView::Diagnostics viewDiagnostics(std::size_t slot) const {
        return computedView_.diagnostics(slot);
    }

private:
    rhi::IRhi* rhi_ = nullptr;
    std::string shaderDirectory_;
    std::shared_ptr<const void> shaderLease_;
    bool objectShadowPrepared_{}, bindlessTextures_{}, irradianceClipmapActive_{}, probeFieldActive_{};
    bool referenceCameraPrepared_{}, opaqueRadiance_{}, surfaceRadiance_{}, shadowHistory_{}, singlePassOpaquePrepared_{};
    VkRenderPass overlayDepthPass_{}, radianceValidationPass_{}, radianceDepthCopyPass_{};
    unsigned snapshotAttachments_{};
    std::size_t currentFrame_{};
    std::uint32_t qaIsolationMode_{}, qaEffectMode_{};
    bool lightingEnabled_{}, opaqueRadianceActive_{};
    SceneMaterialViewPolicies prepareMaterialLightingPipelines(const Sources&);
    void destroyHairIntegralPipelines() noexcept;
    void destroyMaterialClassPipelines() noexcept;
    void prepareDefaultIsolationPipeline(VkPipeline,const rhi::GraphicsPipelineDesc&);
    void destroyMaterialLightingPipelines() noexcept;
    SceneMaterialUv materialUv_;
    SceneComputedMaterialView computedView_;
    struct MaterialShaderVariant {
        VkShaderModule scene=VK_NULL_HANDLE,lighting=VK_NULL_HANDLE;
        std::string path;
        VkShaderModule coverage=VK_NULL_HANDLE,lightingCoverage=VK_NULL_HANDLE;
        std::array<VkShaderModule,4> defaultIsolation{};
    };
    std::vector<MaterialShaderVariant> materialShaderVariants_;
    struct MaterialLightingGroup {
        VkPipeline first;
        std::array<VkPipeline,3> second;
        struct Variant {
            LitSurfaceKey first;
            VkPipeline second{};
            VkPipeline reuse{};
        };
        std::vector<Variant> lit;
    };
    std::vector<MaterialLightingGroup> materialLightingPipelines_;
    std::vector<std::pair<VkPipeline,VkPipeline>> defaultIsolationPipelines_;
    VkRenderPass defaultIsolationRenderPass_=VK_NULL_HANDLE;
    std::string defaultIsolationFallback_;
    bool independentCoverageNeeded_=false;
    bool ellipseCoverageNeeded_=false;
    std::array<bool,6> materialDepthPoliciesNeeded_{};
    // Slot 0 is read-only early depth, 1-3 are authored states, 4-5 are early versions of 2-3, 6 specializes refraction.
    std::vector<std::pair<VkPipeline,std::array<VkPipeline,7>>> materialDepthPipelines_;
    bool lightingOrdinaryNeeded_=false,lightingBlendNeeded_=false;
    bool lightingFallbackNeeded_=false,lightingIntegralNeeded_=false;
    std::array<VkPipeline,4> ordinaryOpaquePipelines_{};
    std::array<VkPipeline,4> ordinaryOpaqueSnapshotPipelines_{};
    std::array<VkPipeline,4> ordinaryEarlyDepthPipelines_{},ordinaryEarlyDepthSnapshotPipelines_{};
    std::array<VkPipeline,4> opaqueRadianceColor_{},opaqueRadianceSnapshot_{};
    std::array<VkPipeline,4> ordinaryRadiancePipelines_{},ordinaryRadianceValidationPipelines_{};
    static constexpr unsigned kMaterialClassVariantCount = kAssetMaterialClassCount;
    std::array<bool,kMaterialClassVariantCount> lightingClassesNeeded_{};
    std::array<std::array<VkPipeline,4>,kMaterialClassVariantCount> materialClassPipelines_{};
    std::array<std::array<VkPipeline,4>,kMaterialClassVariantCount> materialClassSnapshotPipelines_{};
    std::array<std::array<VkPipeline,4>,kMaterialClassVariantCount> materialClassEarlyDepthPipelines_{},materialClassEarlyDepthSnapshotPipelines_{};
    std::array<MaterialFeatureSpecialization,kMaterialClassVariantCount> materialClassFeatureSpecializations_{};
    std::array<VkPipeline,8> hairIntegralPipelines_{};
    std::array<VkPipeline,4> hairIntegralSnapshotPipelines_{};
    VkSampleCountFlagBits rasterizationSamples_=VK_SAMPLE_COUNT_1_BIT;
    VkPipeline radianceCommitPipeline_=VK_NULL_HANDLE;
    VkPipeline radianceDepthCopyPipeline_=VK_NULL_HANDLE;
    void createOpaqueRadiancePipelines(const rhi::GraphicsPipelineDesc& color,
        const rhi::GraphicsPipelineDesc& snapshot, unsigned facings, bool cull);
    void destroyOpaqueRadiancePipelines() noexcept;
};
} // namespace azurerender

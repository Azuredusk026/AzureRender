#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "assets/MaterialUvPolicy.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/MaterialSampling.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RenderContext.hpp"
#include "render/reload/SceneProgramSettings.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/VulkanRhi.hpp"
#include "rhi/VulkanPipelineCache.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string_view>

namespace azurerender {
#if defined(AZURE_SURFACE_RADIANCE_DIAGNOSTICS)
static constexpr bool kSurfaceRadianceDiagnostics=true;
#else
static constexpr bool kSurfaceRadianceDiagnostics=false;
#endif
#if defined(AZURE_SURFACE_RADIANCE_FRAME_SELECTION)
static constexpr bool kSurfaceRadianceFrameSelection=true;
#else
static constexpr bool kSurfaceRadianceFrameSelection=false;
#endif

void SceneMaterialSampling::destroyUvShaderModule(VkShaderModule module) {
    if (!materialUv_.releaseShader(module)) rhi_->destroyShaderModule(module);
}

VkPipeline SceneMaterialSampling::createMaterialUvGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc) {
    const auto original = rhi_->createGraphicsPipeline(desc);
    try {
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
        computedView_.prepare(original, desc, materialUv_.shaderPaths());
#endif
        if (materialUv_.needed()) materialUv_.prepare(original, desc);
        return original;
    } catch (...) {
        rhi_->destroyPipeline(original);
        throw;
    }
}

void SceneMaterialSampling::prepare(const RenderContext& context, const Setup& setup, const Sources& sources) {
    if (!context.rhi || rhi_) throw std::logic_error("Material sampling requires a fresh backend binding");
    if (std::find(sources.begin(), sources.end(), nullptr) != sources.end())
        throw std::invalid_argument("Material sampling requires valid source assets");
    shaderDirectory_ = context.shaderDirectory;
    if (const auto* programs = SceneProgramSettings::get(context.renderSettings)) {
        shaderDirectory_ = programs->directory;
        shaderLease_ = programs->lease;
    }
    rhi_ = context.rhi;
    defaultIsolationRenderPass_ = context.sceneRenderPass;
    rasterizationSamples_ = context.rasterizationSamples;
    objectShadowPrepared_ = setup.objectShadows;
    bindlessTextures_ = setup.bindless;
    irradianceClipmapActive_ = setup.clipmap;
    probeFieldActive_ = setup.probeField;
    referenceCameraPrepared_ = setup.referenceCamera;
    opaqueRadiance_ = setup.opaqueRadiance;
    surfaceRadiance_ = setup.surfaceRadiance;
    shadowHistory_ = setup.shadowHistory;
    singlePassOpaquePrepared_ = setup.singlePassOpaque;
    overlayDepthPass_ = setup.overlay;
    radianceValidationPass_ = setup.validation;
    radianceDepthCopyPass_ = setup.depthCopy;
    snapshotAttachments_ = setup.snapshotAttachments;
    try {
        const auto policies = prepareMaterialLightingPipelines(sources);
        computedView_.initialize(*rhi_, querySceneMaterialView({
            context.physicalDevice, context.depthTestEnabled, context.fragmentQuadControl,
            bindlessTextures_, rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT, materialUv_.needed(),
            referenceCameraPrepared_, irradianceClipmapActive_, probeFieldActive_, objectShadowPrepared_}),
            policies, setup.frameCount);
    } catch (...) {
        reset();
        throw;
    }
}

void SceneMaterialSampling::beginFrame(std::size_t slot, bool depthAvailable, const ComputedMaterialViewInputs& view, bool lit, bool radiance,
                                       std::uint32_t isolation, std::uint32_t effect) {
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
    computedView_.updateFrame(slot, depthAvailable, view);
#else
    (void)depthAvailable;
    (void)view;
#endif
    currentFrame_ = slot;
    lightingEnabled_ = lit;
    opaqueRadianceActive_ = radiance;
    qaIsolationMode_ = isolation;
    qaEffectMode_ = effect;
}

void SceneMaterialSampling::reset() noexcept {
    if (!rhi_) return;
    destroyMaterialLightingPipelines();
    destroyMaterialClassPipelines();
    destroyHairIntegralPipelines();
    materialUv_.reset();
    shaderLease_.reset();
    rhi_ = nullptr;
    lightingEnabled_ = opaqueRadianceActive_ = false;
    independentCoverageNeeded_ = ellipseCoverageNeeded_ = false;
    lightingOrdinaryNeeded_ = lightingBlendNeeded_ = lightingFallbackNeeded_ = lightingIntegralNeeded_ = false;
    materialDepthPoliciesNeeded_ = {};
    lightingClassesNeeded_ = {};
    currentFrame_ = qaIsolationMode_ = qaEffectMode_ = 0;
}

VkPipeline SceneMaterialSampling::lightingVariant(VkPipeline base) const {
    const auto it = std::find_if(materialLightingPipelines_.begin(), materialLightingPipelines_.end(),
        [base](const auto& group) { return group.first == base; });
    return it == materialLightingPipelines_.end() ? VK_NULL_HANDLE : it->second[0];
}

void SceneMaterialSampling::prepareReadOnlyDepth(VkPipeline reference, const rhi::GraphicsPipelineDesc& early, bool refraction) {
    auto slot = std::find_if(materialDepthPipelines_.begin(), materialDepthPipelines_.end(),
        [reference](const auto& entry) { return entry.first == reference; });
    if (slot == materialDepthPipelines_.end()) {
        materialDepthPipelines_.emplace_back(reference, std::array<VkPipeline,7>{});
        slot = std::prev(materialDepthPipelines_.end());
    }
    if (slot->second[0]) throw std::logic_error("Read-only depth pipeline already prepared");
    slot->second[0] = rhi_->createGraphicsPipeline(early);
    if (refraction) {
        auto glass = early;
        constexpr auto policy = refractionBlendFeatures();
        glass.fragmentSpecialization = {{1, static_cast<std::uint32_t>(AssetMaterialClass::Generic)},
            {2, policy.fixedMask}, {3, policy.fixedValue}};
        try {
            slot->second[6] = rhi_->createGraphicsPipeline(glass);
        } catch (const std::exception& error) {
            RuntimeDiagnostics::instance().info("render", std::string("Refraction specialization fallback: ") + error.what());
        }
    }
}

SceneMaterialViewPolicies SceneMaterialSampling::prepareMaterialLightingPipelines(const Sources& sources) {
    lightingOrdinaryNeeded_=lightingBlendNeeded_=lightingFallbackNeeded_=lightingIntegralNeeded_=false;
    lightingClassesNeeded_={};
    independentCoverageNeeded_=ellipseCoverageNeeded_=false;
    materialUv_.initialize(*rhi_, referenceCameraPrepared_);
    materialDepthPoliciesNeeded_={};
    SceneMaterialViewPolicies policies;
    const auto inspect=[&](const auto& asset){for(const auto& material:asset.materials){
        validateMaterialUvPolicy(material);
        independentCoverageNeeded_|=material.coverageTexture.present;
        ellipseCoverageNeeded_|=material.coverageTexture.lodPolicy==AssetMaterial::CoverageTexture::LodPolicy::EllipseMajor;
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
        policies.observe(material);
#endif
        if (material.materialFeatures & MaterialFeatureMirroredCoarseUv) {
            materialUv_.requireClass(material.materialClass);
        }
        if(material.unlitTextureLayers.present&&material.unlitTextureLayers.depthCompare==UnlitTextureLayers::DepthCompare::LessOrEqual)
            materialDepthPoliciesNeeded_[1]=true;
        if(material.blendDepth.present)materialDepthPoliciesNeeded_[(material.blendDepth.write?2U:0U)
            |(material.blendDepth.compare==AssetMaterial::BlendDepth::Compare::LessOrEqual?1U:0U)]=true;
        if (earlyDepthWritingBlendMaterial(material)) {
            const bool inclusive = material.blendDepth.compare == AssetMaterial::BlendDepth::Compare::LessOrEqual;
            materialDepthPoliciesNeeded_[inclusive ? 5 : 4] = true;
        }
        if(!extendedMaterialLighting(material))continue;
        const bool integral=(material.materialFeatures&MaterialFeatureHairPixelIntegral)!=0;
        if(integral&&rasterizationSamples_==VK_SAMPLE_COUNT_1_BIT)lightingIntegralNeeded_=true;
        else if(material.alphaMode==AssetAlphaMode::Blend)lightingBlendNeeded_=true;
        else if(integral)lightingFallbackNeeded_=true;
        else if(ordinaryOpaqueMaterial(material))lightingOrdinaryNeeded_=true;
        else if(unsigned(material.materialClass)<lightingClassesNeeded_.size())
            lightingClassesNeeded_[unsigned(material.materialClass)]=true;
        else lightingFallbackNeeded_=true;
        if(material.materialFeatures&MaterialFeatureSceneTint)lightingBlendNeeded_=true;
    }};
    for (const auto* source : sources) inspect(*source);
    return policies;
}
VkShaderModule SceneMaterialSampling::createMaterialShaderModule(const std::string& path) {
    const auto module=createUvShaderModule(path);
    try{materialShaderVariants_.push_back({module,VK_NULL_HANDLE,path});}
    catch(...){destroyUvShaderModule(module);throw;}
    return module;
}
void SceneMaterialSampling::destroyMaterialShaderModule(VkShaderModule module) {
    const auto it=std::find_if(materialShaderVariants_.begin(),materialShaderVariants_.end(),
        [&](const auto& variant){return variant.scene==module;});
    if(it!=materialShaderVariants_.end()){
        if(it->lighting)destroyUvShaderModule(it->lighting);
        if(it->coverage)destroyUvShaderModule(it->coverage);
        if(it->lightingCoverage)destroyUvShaderModule(it->lightingCoverage);
        for(auto extra:it->defaultIsolation)if(extra)destroyUvShaderModule(extra);
        materialShaderVariants_.erase(it);
    }
    destroyUvShaderModule(module);
}
namespace {
struct LightingRequirements {
    bool fallback, integral, ordinary, coverage;
};
template<class Shaders, class Classes, class Load, class Emit>
void visitLightingVariants(const rhi::GraphicsPipelineDesc& desc, Shaders& shaders,
                           const Classes& classes, LightingRequirements requirements,
                           Load load, Emit emit) {
    auto it=std::find_if(shaders.begin(),shaders.end(),
        [&](const auto& variant){return variant.scene==desc.fragmentShader;});
    if (it == shaders.end()) return;
    bool needed = requirements.fallback;
    if(integralMaterialProgram(it->path))
        needed = requirements.integral;
    else for(const auto& value:desc.fragmentSpecialization){
        if(value.id==0&&value.value)needed=requirements.ordinary;
        if(value.id==1)needed=value.value<classes.size()&&classes[value.value];
    }
    if (!needed && !requirements.coverage) return;
    const auto& path = it->path;
    const auto end = path.rfind(".frag.spv");
    if (isSharedLightingFragment(path)) requirements.coverage = false;
    const bool cached = end != std::string::npos &&
        ((end >= 15 && path.compare(end-15,15,"_radiance_stats")==0) ||
         (end >= 9 && path.compare(end-9,9,"_radiance")==0));
    for (unsigned policy = 1; policy < 4; ++policy) {
        if ((policy & 1U) && !needed) continue;
        if ((policy & 2U) && !requirements.coverage) continue;
        auto& module = policy == 1 ? it->lighting : policy == 2 ? it->coverage : it->lightingCoverage;
        if (!module) module = load(materialFallbackFragment(path,(policy&1U)!=0,(policy&2U)!=0));
        auto extended = desc;
        extended.fragmentShader = module;
        if (cached && extended.colorAttachmentCount > 3)
            for (std::size_t i = 2; i < extended.colorWriteMasks.size(); ++i) extended.colorWriteMasks[i] = 0;
        emit(policy-1, std::move(extended));
    }
}
}
VkPipeline SceneMaterialSampling::createMaterialGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc) {
    const auto scene=createMaterialDepthPipeline(desc);
    std::array<VkPipeline,3> variants{};
    try{
        visitLightingVariants(desc, materialShaderVariants_, lightingClassesNeeded_,
            {desc.alphaBlend ? lightingBlendNeeded_ : lightingFallbackNeeded_,
             lightingIntegralNeeded_, lightingOrdinaryNeeded_, independentCoverageNeeded_},
            [&](const auto& path) { return createUvShaderModule(path); },
            [&](unsigned index, const auto& variant) { variants[index] = createMaterialDepthPipeline(variant); });
        if (variants[0] || variants[1]) materialLightingPipelines_.push_back({scene,variants,{}});
    }catch(...){for(auto pipeline:variants)if(pipeline)rhi_->destroyPipeline(pipeline);rhi_->destroyPipeline(scene);throw;}
    return scene;
}
VkPipeline SceneMaterialSampling::createMaterialDepthPipeline(const rhi::GraphicsPipelineDesc& desc) {
    const auto scene=createMaterialUvGraphicsPipeline(desc);
    prepareDefaultIsolationPipeline(scene,desc);
    if(!desc.alphaBlend||!desc.depthTest
        ||desc.depthWrite||desc.depthCompare!=VK_COMPARE_OP_LESS)return scene;
    std::array<VkPipeline,7> variants{};
    try {
        for(unsigned policy=1;policy<4;++policy)if(materialDepthPoliciesNeeded_[policy]) {
            auto variant=desc;variant.depthWrite=(policy&2U)!=0;
            variant.depthCompare=(policy&1U)?VK_COMPARE_OP_LESS_OR_EQUAL:VK_COMPARE_OP_LESS;
            variants[policy]=createMaterialUvGraphicsPipeline(variant);
        }
        // Keep the authored depth variants for mixed scenes and optional shader fallbacks.
        if ((materialDepthPoliciesNeeded_[4] || materialDepthPoliciesNeeded_[5])
            && desc.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT && !desc.depthBias && !desc.stencil) {
            const auto source = std::find_if(materialShaderVariants_.begin(), materialShaderVariants_.end(),
                [&](const auto& item) { return desc.fragmentShader == item.scene || desc.fragmentShader == item.lighting; });
            if (source != materialShaderVariants_.end() && !integralMaterialProgram(source->path)) {
                VkShaderModule early = VK_NULL_HANDLE;
                try {
                    const auto path = sceneFragmentVariant(source->path, false, false, false,
                        source->lighting == desc.fragmentShader, false, true);
                    early = rhi_->createShaderModule(readBinaryFile(path));
                    for (unsigned slot = 4; slot < 6; ++slot) {
                        if (!materialDepthPoliciesNeeded_[slot]) continue;
                        auto variant = desc;
                        variant.fragmentShader = early;
                        variant.depthWrite = true;
                        variant.depthCompare = slot == 5 ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
                        variants[slot] = rhi_->createGraphicsPipeline(variant);
                    }
                } catch (const std::exception& error) {
                    RuntimeDiagnostics::instance().info("render", std::string("Early blend depth fallback: ") + error.what());
                }
                if (early) rhi_->destroyShaderModule(early);
            }
        }

        if(std::any_of(variants.begin(),variants.end(),[](auto value){return value!=VK_NULL_HANDLE;}))
            materialDepthPipelines_.emplace_back(scene,variants);
    }catch(...) {
        for(auto pipeline:variants)if(pipeline)rhi_->destroyPipeline(pipeline);
        rhi_->destroyPipeline(scene);throw;
    }
    return scene;
}
void SceneMaterialSampling::prepareDefaultIsolationPipeline(VkPipeline scene,const rhi::GraphicsPipelineDesc& desc) {
#if defined(AZURE_DEFAULT_ISOLATION_VARIANTS)
    // Preparation runs before submission; the original pipeline remains caller-owned.
    if(!defaultIsolationFallback_.empty()||desc.renderPass!=defaultIsolationRenderPass_
        ||desc.rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT||desc.alphaBlend)return;
    if(std::none_of(desc.fragmentSpecialization.begin(),desc.fragmentSpecialization.end(),
        [](const auto& value){return value.id==0&&value.value==VK_TRUE;}))return;
    for(auto& source:materialShaderVariants_){
        const std::array<VkShaderModule,4> modules{source.scene,source.lighting,source.coverage,source.lightingCoverage};
        const auto found=std::find(modules.begin(),modules.end(),desc.fragmentShader);
        if(found==modules.end()||source.path.find("_early.frag.spv")==std::string::npos)continue;
        const auto policy=static_cast<unsigned>(found-modules.begin());
        VkPipeline pipeline=VK_NULL_HANDLE;
        try{
            if(defaultIsolationPipelines_.size()>=16)throw std::runtime_error("Default isolation pipeline limit exceeded");
            auto& module=source.defaultIsolation[policy];
            if(!module){
                auto file=sceneFragmentVariant(source.path,false,false,false,(policy&1U)!=0,(policy&2U)!=0);
                file.insert(file.size()-9,"_isolation0");
                module=createUvShaderModule(file);
            }
            auto isolated=desc;isolated.fragmentShader=module;isolated.fragmentSpecialization.push_back({4,0});
            pipeline=createMaterialUvGraphicsPipeline(isolated);
            defaultIsolationPipelines_.emplace_back(scene,pipeline);
        }catch(const std::exception& error){
            if(pipeline)rhi_->destroyPipeline(pipeline);
            for(const auto& entry:defaultIsolationPipelines_)rhi_->destroyPipeline(entry.second);
            defaultIsolationPipelines_.clear();defaultIsolationFallback_=error.what();
            RuntimeDiagnostics::instance().print("render","Default isolation preparation fallback: "+defaultIsolationFallback_);
        }
        return;
    }
#else
    (void)scene;(void)desc;
#endif
}
VkPipeline SceneMaterialSampling::createCoverageGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc,const std::string& path) {
    const Shader module(*this, sceneFragmentVariant(path, false, false, false, false, true));
    auto variant = desc;
    variant.fragmentShader = module.get();
    return createMaterialUvGraphicsPipeline(variant);
}
VkPipeline SceneMaterialSampling::materialLightingPipeline(const AssetMaterial& material,VkPipeline scene) const {
    const auto policy=(extendedMaterialLighting(material)?1U:0U)|(material.coverageTexture.present?2U:0U);
    if(policy) {
        const auto it=std::find_if(materialLightingPipelines_.begin(),materialLightingPipelines_.end(),
            [&](const auto& variant){return variant.first==scene;});
        if(it==materialLightingPipelines_.end()||!it->second[policy-1])throw std::logic_error("Explicit material lighting/coverage pipeline is unavailable");
        scene=it->second[policy-1];
        if (!it->lit.empty() && lightingEnabled_ && !qaIsolationMode_ && !qaEffectMode_
            && specializedLitSurface(material)) {
            const auto key = litSurfaceKey(material);
            for (const auto& entry : it->lit) if (entry.first == key && entry.second) {
                scene = opaqueRadianceActive_ && entry.reuse && reusableFabric(material,1.F)
                    ? entry.reuse : entry.second;
                break;
            }
        }
    }
    const auto depthPolicy=material.blendDepth.present
        ?(material.blendDepth.write?2U:0U)|(material.blendDepth.compare==AssetMaterial::BlendDepth::Compare::LessOrEqual?1U:0U)
        :(material.unlitTextureLayers.present&&material.unlitTextureLayers.depthCompare==UnlitTextureLayers::DepthCompare::LessOrEqual?1U:0U);
    if(depthPolicy || earlyReadOnlyBlendMaterial(material) || earlyLitReadOnlyBlendMaterial(material)) {
        const auto it=std::find_if(materialDepthPipelines_.begin(),materialDepthPipelines_.end(),
            [&](const auto& variant){return variant.first==scene;});
        if (it != materialDepthPipelines_.end() && it->second[depthPolicy]) {
            const auto early = depthPolicy >= 2 && earlyDepthWritingBlendMaterial(material)
                ? it->second[depthPolicy + 2] : VK_NULL_HANDLE;
            scene = early ? early : it->second[depthPolicy];
            if (it->second[6] && earlyRefractionMaterial(material)) scene = it->second[6];
        }
        else if(depthPolicy) throw std::logic_error("Explicit surface depth pipeline is unavailable");
    }
    if(qaIsolationMode_==0){
        const auto found=std::find_if(defaultIsolationPipelines_.begin(),defaultIsolationPipelines_.end(),
            [&](const auto& entry){return entry.first==scene;});
        if(found!=defaultIsolationPipelines_.end())return found->second;
    }
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
    return computedView_.select(scene, currentFrame_);
#else
    return scene;
#endif
}
void SceneMaterialSampling::destroyMaterialLightingPipelines() noexcept {
    computedView_.reset();
    materialUv_.releaseVariants();
    if(rhi_){
        for(const auto& entry:defaultIsolationPipelines_)rhi_->destroyPipeline(entry.second);
        for(const auto& variant:materialDepthPipelines_)for(auto pipeline:variant.second)if(pipeline)rhi_->destroyPipeline(pipeline);
        for(const auto& variant:materialLightingPipelines_)for(auto pipeline:variant.second)if(pipeline)rhi_->destroyPipeline(pipeline);
        for (const auto& group : materialLightingPipelines_)
            for (const auto& item : group.lit) {
                if (item.reuse) rhi_->destroyPipeline(item.reuse);
                if (item.second) rhi_->destroyPipeline(item.second);
            }
        for(const auto& variant:materialShaderVariants_){
            if(variant.lighting)destroyUvShaderModule(variant.lighting);
            if(variant.coverage)destroyUvShaderModule(variant.coverage);
            if(variant.lightingCoverage)destroyUvShaderModule(variant.lightingCoverage);
            for(auto module:variant.defaultIsolation)if(module)destroyUvShaderModule(module);
            destroyUvShaderModule(variant.scene);
        }
    }
    materialDepthPipelines_.clear();materialLightingPipelines_.clear();materialShaderVariants_.clear();
    defaultIsolationPipelines_.clear();defaultIsolationFallback_.clear();defaultIsolationRenderPass_=VK_NULL_HANDLE;
}
void SceneMaterialSampling::destroyOpaqueRadiancePipelines() noexcept {
    for (auto* set : {&opaqueRadianceColor_, &opaqueRadianceSnapshot_}) {
        for (auto& pipeline : *set) {
            if (pipeline) rhi_->destroyPipeline(pipeline);
            pipeline = VK_NULL_HANDLE;
        }
    }
}

void SceneMaterialSampling::createOpaqueRadiancePipelines(const rhi::GraphicsPipelineDesc& color,
        const rhi::GraphicsPipelineDesc& snapshot, unsigned facings, bool cull) {
    const auto compatible = [](const auto& desc) {
        return desc.depthTest && desc.depthWrite && desc.depthCompare == VK_COMPARE_OP_LESS && !desc.alphaBlend;
    };
    if (!compatible(color) || !compatible(snapshot) || color.colorAttachmentCount != 3 ||
        snapshot.colorAttachmentCount != 2) return;
    std::array<VkShaderModule,3> programs{};
    try {
        const std::array<const char*,3> names{
            "/opaque_radiance.vert.spv", "/opaque_radiance.frag.spv", "/opaque_radiance_snapshot.frag.spv"};
        for (unsigned i=0; i<programs.size(); ++i)
            programs[i] = rhi_->createShaderModule(readBinaryFile(shaderDirectory_ + names[i]));
        for (unsigned facing=0; facing<4; ++facing) {
            if (!(facings & (1U << facing))) continue;
            auto create = [&](rhi::GraphicsPipelineDesc desc, VkShaderModule fragment) {
                desc.vertexShader = programs[0];
                desc.fragmentShader = fragment;
                desc.fragmentSpecialization = {{0,VK_TRUE}};
                desc.frontFace = (facing & 1U) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                desc.cullMode = facing>=2 || !cull ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                return rhi_->createGraphicsPipeline(desc);
            };
            opaqueRadianceColor_[facing] = create(color,programs[1]);
            opaqueRadianceSnapshot_[facing] = create(snapshot,programs[2]);
        }
    } catch (const std::exception& error) {
        destroyOpaqueRadiancePipelines();
        RuntimeDiagnostics::instance().info("render",std::string("Opaque radiance pipeline fallback: ") + error.what());
    }
    for (auto module : programs) if (module) rhi_->destroyShaderModule(module);
}

void SceneMaterialSampling::initializeMaterialClassPipelines(const RenderContext& context,
    const rhi::GraphicsPipelineDesc& color,const rhi::GraphicsPipelineDesc& snapshot,const std::string& vertexPath, const Sources& sources) {
    VkShaderModule identityVertex=VK_NULL_HANDLE;
    VkShaderModule historyVertex=VK_NULL_HANDLE;
    VkShaderModule validationModule=VK_NULL_HANDLE;
    const bool sharedLighting = context.msaaSharedLighting &&
        (rasterizationSamples_ == VK_SAMPLE_COUNT_2_BIT || rasterizationSamples_ == VK_SAMPLE_COUNT_4_BIT);
    bool coveredOrdinary = false;
    bool needed=false;
    unsigned ordinaryFacings=0;
    std::array<unsigned,kMaterialClassVariantCount> classFacings{};
    std::array<bool,kMaterialClassVariantCount> classes{};
    std::array<bool,kMaterialClassVariantCount> coveredClasses{};
    std::array<std::uint32_t,kMaterialClassVariantCount> intersections{},combined{};
    intersections.fill(~std::uint32_t{0});
    materialClassFeatureSpecializations_={};
    const auto inspect=[&](const auto& asset){for(const auto& material:asset.materials){
        const unsigned facings=material.doubleSided?12U:3U;
        if (ordinaryOpaqueMaterial(material)) {
            needed = true;
            ordinaryFacings |= facings;
            coveredOrdinary = coveredOrdinary || (sharedLighting && canShareMsaaLighting(material, 1.F));
        }
        else if(material.alphaMode!=AssetAlphaMode::Blend){
            const auto index=unsigned(material.materialClass);
            if(index<classes.size()){
                classes[index]=true;
                classFacings[index]|=facings;
                coveredClasses[index] = coveredClasses[index] || (sharedLighting
                    ? canShareMsaaLighting(material, 1.F) : fullyCoveredClassMaterial(material, 1.F));
                intersections[index]&=material.materialFeatures;
                combined[index]|=material.materialFeatures;
            }
        }
    }};
    for (const auto* source : sources) inspect(*source);
    if(!needed&&std::none_of(classes.begin(),classes.end(),[](bool value){return value;}))return;
    try{
        const auto earlyModule=[&](VkShaderModule module){
            const auto found=std::find_if(materialShaderVariants_.begin(),materialShaderVariants_.end(),
                [&](const auto& variant){return variant.scene==module;});
            if(found==materialShaderVariants_.end())throw std::logic_error("Ordinary material program identity is unavailable");
            const auto file = sharedLighting ? sharedLightingFragment(found->path)
                                             : sceneFragmentVariant(found->path, false, false, false, false, false, true);
            return createMaterialShaderModule(file);
        };
        const bool hasCoveredClass = std::any_of(coveredClasses.begin(), coveredClasses.end(), [](bool value){ return value; });
        const bool early = (needed || hasCoveredClass) && rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT;
        const bool shareColor = sharedLighting && (coveredOrdinary || hasCoveredClass);
        const auto earlyColorModule = (early || shareColor) ? earlyModule(color.fragmentShader) : VK_NULL_HANDLE;
        const auto earlySnapshotModule=early?earlyModule(snapshot.fragmentShader):VK_NULL_HANDLE;
        if (opaqueRadiance_ && needed && early && vertexPath == shaderDirectory_ + "/mesh_object_compute.vert.spv")
            createOpaqueRadiancePipelines(color,snapshot,ordinaryFacings,context.faceCullingEnabled);
        VkShaderModule historyColor=VK_NULL_HANDLE;
        if(needed&&early&&shadowHistory_){
            auto vertex=vertexPath;const auto at=vertex.rfind(".vert.spv");
            if(at==std::string::npos)throw std::logic_error("Shadow history requires a mesh vertex program");
            vertex.insert(at,"_shadow_history");historyVertex=rhi_->createShaderModule(readBinaryFile(vertex));
            const auto found=std::find_if(materialShaderVariants_.begin(),materialShaderVariants_.end(),[&](const auto& variant){return variant.scene==earlyColorModule;});
            if(found==materialShaderVariants_.end())throw std::logic_error("Shadow history material identity is unavailable");
            auto file=found->path;file.insert(file.rfind(".frag.spv"),"_shadow_history");historyColor=createMaterialShaderModule(file);
        }
        VkShaderModule cachedColor=VK_NULL_HANDLE,cachedSnapshot=VK_NULL_HANDLE;
        if(needed&&early&&surfaceRadiance_){
            auto vertex=vertexPath;const auto at=vertex.rfind(".vert.spv");
            if(at==std::string::npos)throw std::logic_error("Surface radiance identity requires a mesh vertex program");
            vertex.insert(at,"_radiance");identityVertex=createUvShaderModule(vertex);
            const auto cachedModule=[&](VkShaderModule module,bool fast=false){
                const auto found=std::find_if(materialShaderVariants_.begin(),materialShaderVariants_.end(),[&](const auto& v){return v.scene==module;});
                if(found==materialShaderVariants_.end())throw std::logic_error("Surface radiance material program identity is unavailable");
                auto file=found->path;file.insert(file.rfind(".frag.spv"),fast?(kSurfaceRadianceDiagnostics?"_radiance_fast_stats":"_radiance_fast"):kSurfaceRadianceDiagnostics?"_radiance_stats":"_radiance");return createMaterialShaderModule(file);
            };
            cachedColor=cachedModule(earlyColorModule,kSurfaceRadianceFrameSelection);cachedSnapshot=cachedModule(earlySnapshotModule);
            if(kSurfaceRadianceFrameSelection)validationModule=createUvShaderModule(shaderDirectory_+"/surface_radiance_validation.frag.spv");
            if(kSurfaceRadianceFrameSelection){auto commit=createUvShaderModule(shaderDirectory_+"/surface_radiance_draw_commit.comp.spv");
                try{radianceCommitPipeline_=rhi_->createComputePipeline({commit,color.layout});}catch(...){destroyUvShaderModule(commit);throw;}
                destroyUvShaderModule(commit);
                if(radianceDepthCopyPass_){
                    auto vertex=createUvShaderModule(shaderDirectory_+"/surface_radiance_depth_copy.vert.spv");
                    VkShaderModule fragment=VK_NULL_HANDLE;
                    try{fragment=createUvShaderModule(shaderDirectory_+"/surface_radiance_depth_copy.frag.spv");
                        rhi::GraphicsPipelineDesc copy;copy.vertexShader=vertex;copy.fragmentShader=fragment;copy.layout=color.layout;
                        copy.renderPass=radianceDepthCopyPass_;copy.colorAttachmentCount=0;copy.cullMode=VK_CULL_MODE_NONE;
                        copy.depthWrite=true;copy.depthCompare=VK_COMPARE_OP_ALWAYS;
                        radianceDepthCopyPipeline_=createMaterialUvGraphicsPipeline(copy);
                    }catch(...){if(fragment)destroyUvShaderModule(fragment);destroyUvShaderModule(vertex);throw;}
                    destroyUvShaderModule(fragment);destroyUvShaderModule(vertex);
                }}

        }
        // Only the loading thread resolves modules and mutates the variant maps.
        RecordingWorkerPool* workers = nullptr;
        RecordingWorkerPool* lightingWorkers = nullptr;
#if !defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS) && !defined(AZURE_DEFAULT_ISOLATION_VARIANTS)
        const auto* vulkan = dynamic_cast<rhi::VulkanRhi*>(rhi_);
        if (context.preparationWorkers && vulkan && !materialUv_.needed()) {
            if (!independentCoverageNeeded_ && !lightingOrdinaryNeeded_ &&
                std::none_of(lightingClassesNeeded_.begin(), lightingClassesNeeded_.end(),
                             [](bool needed) { return needed; })) {
                workers = context.preparationWorkers;
            } else if (vulkan->startedWithEmptyPipelineCache() && !color.alphaBlend && !snapshot.alphaBlend) {
                const auto* flag = std::getenv("AZURERENDER_PARALLEL_MATERIAL_PIPELINES");
                if (!flag || std::string_view(flag) == "1") lightingWorkers = context.preparationWorkers;
            }
        }
#endif
        struct OpaqueGroup {
            VkPipeline* output;
            std::size_t base;
            std::array<std::size_t, 3> variants{}; // Zero is reserved for the first base pipeline.
        };
        std::vector<OpaqueGroup> groups;
        std::vector<rhi::GraphicsPipelineDesc> plans;
        std::vector<RecordingWorkerPool::Task> pending;
        const auto createVariant = [&](VkPipeline& output, const rhi::GraphicsPipelineDesc& desc) {
            if (lightingWorkers) {
                groups.push_back({&output, plans.size()});
                plans.push_back(desc);
                visitLightingVariants(desc, materialShaderVariants_, lightingClassesNeeded_,
                    {lightingFallbackNeeded_, lightingIntegralNeeded_, lightingOrdinaryNeeded_, independentCoverageNeeded_},
                    [&](const auto& path) { return createUvShaderModule(path); },
                    [&](unsigned index, auto variant) {
                        groups.back().variants[index] = plans.size();
                        plans.push_back(std::move(variant));
                    });
            } else if (workers) {
                pending.emplace_back([this, slot = &output, desc](std::size_t) {
                    *slot = rhi_->createGraphicsPipeline(desc);
                });
            } else {
                output = createMaterialGraphicsPipeline(desc);
            }
        };
        if(needed)for(unsigned facing=0;facing<4;++facing)if(ordinaryFacings&(1U<<facing)){
            auto desc=color;
            desc.frontFace=(facing&1U)?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
            desc.cullMode=facing>=2?VK_CULL_MODE_NONE:context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
            desc.fragmentSpecialization={{0,VK_TRUE}};
            createVariant(ordinaryOpaquePipelines_[facing], desc);
            if (early || coveredOrdinary) {
                auto covered = desc;
                covered.fragmentShader = earlyColorModule;
                covered.minSampleShading = 0.F;
                if(historyVertex){covered.vertexShader=historyVertex;covered.fragmentShader=historyColor;}
                if(identityVertex&&!kSurfaceRadianceFrameSelection){covered.vertexShader=identityVertex;covered.fragmentShader=cachedColor;}
                createVariant(ordinaryEarlyDepthPipelines_[facing], covered);
                if(identityVertex&&kSurfaceRadianceFrameSelection){
                    auto fast=covered;fast.vertexShader=identityVertex;fast.fragmentShader=cachedColor;
                    ordinaryRadiancePipelines_[facing]=createMaterialUvGraphicsPipeline(fast);
                    if(radianceValidationPass_){auto validation=fast;validation.fragmentShader=validationModule;validation.depthWrite=true;
                        validation.renderPass=radianceValidationPass_;validation.colorAttachmentCount=0;validation.colorWriteMasks.clear();
                        ordinaryRadianceValidationPipelines_[facing]=createMaterialUvGraphicsPipeline(validation);}
                }
            }
            desc=snapshot;
            desc.frontFace=(facing&1U)?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
            desc.cullMode=facing>=2?VK_CULL_MODE_NONE:context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
            desc.fragmentSpecialization={{0,VK_TRUE}};
            createVariant(ordinaryOpaqueSnapshotPipelines_[facing], desc);
            if(early){auto covered=desc;covered.fragmentShader=earlySnapshotModule;
                if(identityVertex){covered.vertexShader=identityVertex;covered.fragmentShader=cachedSnapshot;
                    for(std::size_t i=2;i<covered.colorWriteMasks.size();++i)covered.colorWriteMasks[i]=0xf;}
                createVariant(ordinaryEarlyDepthSnapshotPipelines_[facing], covered);}
        }
        // Only specialize observed feature sets. The class pipeline stays available
        // for fades, alternate lighting settings and uncommon material combinations.
        const auto compileLit = [&](VkPipeline base, const rhi::GraphicsPipelineDesc& desc,
                                    unsigned index, unsigned facing, bool early) {
            const auto type = static_cast<AssetMaterialClass>(index);
            const bool cloth = type == AssetMaterialClass::Fabric && early;
            const bool hair = type == AssetMaterialClass::Hair && !early;
            if (workers || (!cloth && !hair) || rasterizationSamples_ != VK_SAMPLE_COUNT_1_BIT || !base) return;
            auto group = std::find_if(materialLightingPipelines_.begin(), materialLightingPipelines_.end(),
                [&](const auto& item) { return item.first == base; });
            auto shader = std::find_if(materialShaderVariants_.begin(), materialShaderVariants_.end(),
                [&](const auto& item) { return item.scene == desc.fragmentShader; });
            if (group == materialLightingPipelines_.end() || shader == materialShaderVariants_.end()) return;
            const auto module = cloth ? shader->lighting : shader->coverage;
            if (!module) return;
            const auto visit = [&](const LoadedAsset& asset) {
                for (const auto& m : asset.materials) {
                    if (m.materialClass != type || m.doubleSided != (facing >= 2) || !specializedLitSurface(m)) continue;
                    auto& entries = group->lit;
                    if (entries.size() >= 4) return;
                    const auto key = litSurfaceKey(m);
                    if (std::any_of(entries.begin(), entries.end(), [&](const auto& item) { return item.first == key; })) continue;
                    auto fixed = desc;
                    fixed.fragmentShader = module;
                    fixed.fragmentSpecialization = {{1,index}, {2,0x3fffffffU}, {3,key.features}, {5,VK_TRUE},
                        {6,key.environment}, {7,key.objectShadow}};
                    entries.push_back({key});
                    try {
                        entries.back().second = rhi_->createGraphicsPipeline(fixed);
                        const bool snapshotPass = desc.colorAttachmentCount == 2;
                        const auto file = std::filesystem::u8path(shader->path).filename();
                        if (cloth && opaqueRadiance_ && vertexPath == shaderDirectory_ + "/mesh_object_compute.vert.spv"
                            && fixed.depthTest && fixed.depthWrite && fixed.depthCompare == VK_COMPARE_OP_LESS
                            && !fixed.alphaBlend && (snapshotPass || desc.colorAttachmentCount == 3)
                            && file == (snapshotPass ? "character_snapshot_object_bindless_clipmap_field_early.frag.spv"
                                                     : "mesh_object_bindless_clipmap_field_early.frag.spv")) {
                            const auto fragment = shaderDirectory_ +
                                (snapshotPass ? "/opaque_lit_snapshot.frag.spv" : "/opaque_lit.frag.spv");
                            auto vertex = rhi_->createShaderModule(readBinaryFile(shaderDirectory_ + "/opaque_radiance.vert.spv"));
                            VkShaderModule pixel{};
                            try {
                                pixel = rhi_->createShaderModule(readBinaryFile(fragment));
                                fixed.vertexShader = vertex;
                                fixed.fragmentShader = pixel;
                                entries.back().reuse = rhi_->createGraphicsPipeline(fixed);
                            } catch (...) {
                                if (pixel) rhi_->destroyShaderModule(pixel);
                                rhi_->destroyShaderModule(vertex);
                                throw;
                            }
                            rhi_->destroyShaderModule(pixel);
                            rhi_->destroyShaderModule(vertex);
                        }

                    } catch (const std::exception& error) {
                        RuntimeDiagnostics::instance().info("render", std::string("Lit surface fallback: ") + error.what());
                    }
                }
            };
            for (const auto* source : sources) visit(*source);
        };

        std::vector<std::function<void()>> deferredLit;
        const auto prepareLit = [&](VkPipeline& base, const rhi::GraphicsPipelineDesc& desc,
                                    unsigned index, unsigned facing, bool early) {
            if (lightingWorkers) {
                deferredLit.emplace_back([&, slot = &base, desc, index, facing, early] {
                    compileLit(*slot, desc, index, facing, early);
                });
            } else compileLit(base, desc, index, facing, early);
        };
        const auto setColorStride = [](rhi::GraphicsPipelineDesc& desc, unsigned index) {
            if (index == static_cast<unsigned>(AssetMaterialClass::Environment))
                desc.vertexBindings.at(1).stride = sizeof(std::array<float, 4>);
        };
        for(unsigned index=0;index<classes.size();++index)if(classes[index]){
            const auto policy=fixedMaterialFeatures(intersections[index],combined[index]);
            materialClassFeatureSpecializations_[index]=policy;
            for(unsigned facing=0;facing<4;++facing)if(classFacings[index]&(1U<<facing)){
                auto desc=color;
                setColorStride(desc, index);
                desc.frontFace=(facing&1U)?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
                desc.cullMode=facing>=2?VK_CULL_MODE_NONE:context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
                desc.fragmentSpecialization={{1,index},{2,policy.fixedMask},{3,policy.fixedValue}};
                createVariant(materialClassPipelines_[index][facing], desc);
                prepareLit(materialClassPipelines_[index][facing], desc, index, facing, false);
                if (earlyColorModule && coveredClasses[index]) {
                    auto covered = desc;
                    covered.fragmentShader = earlyColorModule;
                    covered.minSampleShading = 0.F;
                    createVariant(materialClassEarlyDepthPipelines_[index][facing], covered);
                    prepareLit(materialClassEarlyDepthPipelines_[index][facing], covered, index, facing, true);
                }
                desc=snapshot;
                setColorStride(desc, index);
                desc.frontFace=(facing&1U)?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
                desc.cullMode=facing>=2?VK_CULL_MODE_NONE:context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
                desc.fragmentSpecialization={{1,index},{2,policy.fixedMask},{3,policy.fixedValue}};
                createVariant(materialClassSnapshotPipelines_[index][facing], desc);
                prepareLit(materialClassSnapshotPipelines_[index][facing], desc, index, facing, false);
                if(early&&coveredClasses[index]){auto covered=desc;covered.fragmentShader=earlySnapshotModule;
                    createVariant(materialClassEarlyDepthSnapshotPipelines_[index][facing], covered);
                    prepareLit(materialClassEarlyDepthSnapshotPipelines_[index][facing], covered, index, facing, true);
                }
            }
        }
        if (!pending.empty()) workers->runWithCaller(std::move(pending));
        if (!plans.empty()) {
            // Reserve before dispatch so publishing handles cannot allocate.
            materialLightingPipelines_.reserve(materialLightingPipelines_.size() + groups.size());
            RuntimeDiagnostics::instance().info("render", "Parallel material pipelines: " +
                std::to_string(plans.size()) + " requests, " +
                std::to_string(lightingWorkers->recordingThreadCount()) + " available threads");
            const auto pipelines = rhi::createPipelineBatch(*lightingWorkers, plans.size(),
                [&](std::size_t index) { return plans[index].fragmentShader; },
                [&](std::size_t index) { return rhi_->createGraphicsPipeline(plans[index]); },
                [&](VkPipeline pipeline) { rhi_->destroyPipeline(pipeline); });
            for (const auto& group : groups) {
                *group.output = pipelines[group.base];
                std::array<VkPipeline, 3> variants{};
                for (std::size_t i = 0; i < variants.size(); ++i)
                    if (group.variants[i]) variants[i] = pipelines[group.variants[i]];
                if (variants[0] || variants[1])
                    materialLightingPipelines_.push_back({*group.output, variants, {}});
            }
            for (const auto& prepare : deferredLit) prepare();
        }
        if (shareColor) RuntimeDiagnostics::instance().info("render",
            "MSAA shared lighting pipelines ready: samples=" + std::to_string(rasterizationSamples_));
    }catch(...){if(historyVertex)rhi_->destroyShaderModule(historyVertex);if(validationModule)destroyUvShaderModule(validationModule);if(identityVertex)destroyUvShaderModule(identityVertex);destroyMaterialClassPipelines();throw;}
    if(historyVertex)rhi_->destroyShaderModule(historyVertex);
    if(validationModule)destroyUvShaderModule(validationModule);
    if(identityVertex)destroyUvShaderModule(identityVertex);
}
void SceneMaterialSampling::destroyMaterialClassPipelines() noexcept {
    materialClassFeatureSpecializations_={};
    if(!rhi_)return;
    destroyOpaqueRadiancePipelines();
    if(radianceDepthCopyPipeline_)rhi_->destroyPipeline(radianceDepthCopyPipeline_);radianceDepthCopyPipeline_=VK_NULL_HANDLE;
    if(radianceCommitPipeline_)rhi_->destroyPipeline(radianceCommitPipeline_);radianceCommitPipeline_=VK_NULL_HANDLE;
    for(auto* variants:{&materialClassPipelines_,&materialClassSnapshotPipelines_,&materialClassEarlyDepthPipelines_,&materialClassEarlyDepthSnapshotPipelines_})
        for(auto& facing:*variants)for(auto& pipeline:facing){
            if(pipeline)rhi_->destroyPipeline(pipeline);pipeline=VK_NULL_HANDLE;
        }
    for(auto* pipelines:{&ordinaryOpaquePipelines_,&ordinaryOpaqueSnapshotPipelines_,&ordinaryEarlyDepthPipelines_,&ordinaryEarlyDepthSnapshotPipelines_,&ordinaryRadiancePipelines_,&ordinaryRadianceValidationPipelines_})
        for(auto& pipeline:*pipelines){if(pipeline)rhi_->destroyPipeline(pipeline);pipeline=VK_NULL_HANDLE;}
}

VkPipeline SceneMaterialSampling::ordinaryOpaquePipeline(const AssetMaterial& material,bool mirrored,bool snapshot,float nodeOpacity) const noexcept {
    const auto facing=surfaceFacingIndex(material.doubleSided,mirrored);
    if (opaqueRadianceActive_ && opaqueRadianceMaterial(material,nodeOpacity)) {
        const auto cached = (snapshot ? opaqueRadianceSnapshot_ : opaqueRadianceColor_)[facing];
        if (cached) return cached;
    }
    const auto early = (snapshot ? ordinaryEarlyDepthSnapshotPipelines_ : ordinaryEarlyDepthPipelines_)[facing];
    if (early && fullyCoveredOrdinaryMaterial(material, nodeOpacity) &&
        (rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT || (!snapshot && canShareMsaaLighting(material, nodeOpacity))))
        return early;
    return (snapshot?ordinaryOpaqueSnapshotPipelines_:ordinaryOpaquePipelines_)[facing];
}

VkPipeline SceneMaterialSampling::materialClassPipeline(const AssetMaterial& material,bool mirrored,bool snapshot,float nodeOpacity) const noexcept {
    const auto index=unsigned(material.materialClass);
    if(material.alphaMode==AssetAlphaMode::Blend||index>=kMaterialClassVariantCount)return VK_NULL_HANDLE;
    if(!materialClassFeatureSpecializations_[index].matches(material.materialFeatures))return VK_NULL_HANDLE;
    if (rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT ? fullyCoveredClassMaterial(material, nodeOpacity)
                                                        : !snapshot && canShareMsaaLighting(material, nodeOpacity)) {
        const auto early=(snapshot?materialClassEarlyDepthSnapshotPipelines_:materialClassEarlyDepthPipelines_)[index][surfaceFacingIndex(material.doubleSided,mirrored)];
        if(early)return early;
    }
    return (snapshot?materialClassSnapshotPipelines_:materialClassPipelines_)[index][surfaceFacingIndex(material.doubleSided,mirrored)];
}

void SceneMaterialSampling::initializeHairIntegralPipelines(const RenderContext& context,
    const rhi::GraphicsPipelineDesc& base, const Sources& sources) {
    bool opaque=false,blend=false;
    const auto inspect=[&](const auto& asset){for(const auto& material:asset.materials){
        if((material.materialFeatures&MaterialFeatureHairPixelIntegral)==0)continue;
        if(material.alphaMode==AssetAlphaMode::Blend)blend=true;else opaque=true;
    }};
    for (const auto* source : sources) inspect(*source);
    const bool multisample=context.rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT;
    if((!opaque&&!blend)||multisample)return;
    std::string suffix=objectShadowPrepared_?"_object":"";
    if(bindlessTextures_)suffix+="_bindless";
    VkShaderModule color=VK_NULL_HANDLE,snapshot=VK_NULL_HANDLE;
    try {
        color=createMaterialShaderModule(shaderDirectory_+sceneFragmentVariant("/mesh_integral"+suffix+".frag.spv",false,irradianceClipmapActive_,probeFieldActive_));
        if(opaque)snapshot=createMaterialShaderModule(shaderDirectory_+sceneFragmentVariant("/character_snapshot_integral"+suffix+".frag.spv",false,irradianceClipmapActive_,probeFieldActive_));
        for(unsigned kind=0;kind<2;++kind){
            if(kind==0?!opaque:!blend)continue;
            for(unsigned facing=0;facing<4;++facing){
                auto desc=base;desc.fragmentShader=color;
                desc.frontFace=(facing&1U)?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
                desc.cullMode=facing>=2?VK_CULL_MODE_NONE:context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
                desc.alphaBlend=kind==1;desc.depthWrite=kind==0;
                hairIntegralPipelines_[kind*4+facing]=createMaterialGraphicsPipeline(desc);
                if(kind==0){
                    desc.fragmentShader=snapshot;desc.renderPass=overlayDepthPass_;desc.colorAttachmentCount=snapshotAttachments_;
                    desc.colorWriteMasks.assign(desc.colorAttachmentCount,0);desc.colorWriteMasks[0]=0xf;desc.colorWriteMasks[1]=0xf;
                    if(singlePassOpaquePrepared_){desc.colorWriteMasks[2]=0xf;desc.colorWriteMasks[3]=0xf;desc.colorWriteMasks[4]=0xf;}
                    desc.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;desc.minSampleShading=0;
                    hairIntegralSnapshotPipelines_[facing]=createMaterialGraphicsPipeline(desc);
                }
            }
        }
    }catch(...){
        if(color)destroyMaterialShaderModule(color);
        if(snapshot)destroyMaterialShaderModule(snapshot);
        destroyHairIntegralPipelines();throw;
    }
    if(color)destroyMaterialShaderModule(color);
    if(snapshot)destroyMaterialShaderModule(snapshot);
}
void SceneMaterialSampling::destroyHairIntegralPipelines() noexcept {
    if(!rhi_)return;
    for(auto& pipeline:hairIntegralPipelines_){if(pipeline)rhi_->destroyPipeline(pipeline);pipeline=VK_NULL_HANDLE;}
    for(auto& pipeline:hairIntegralSnapshotPipelines_){if(pipeline)rhi_->destroyPipeline(pipeline);pipeline=VK_NULL_HANDLE;}
}
VkPipeline SceneMaterialSampling::hairIntegralPipeline(const AssetMaterial& material,bool mirrored,bool snapshot) const {
    const unsigned facing=surfaceFacingIndex(material.doubleSided,mirrored);
    const auto pipeline=snapshot?hairIntegralSnapshotPipelines_[facing]
        :hairIntegralPipelines_[(material.alphaMode==AssetAlphaMode::Blend?4U:0U)+facing];
    if(!pipeline)throw std::logic_error("Hair pixel integral pipeline is unavailable for the material");
    return pipeline;
}

} // namespace azurerender

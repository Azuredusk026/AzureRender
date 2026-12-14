#include "assets/MaterialPixelStorage.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#if defined(AZURE_BATCHED_SHADOW_BOUNDS)
static constexpr unsigned kShadowBoundsTilesPerGroup=8;
#else
static constexpr unsigned kShadowBoundsTilesPerGroup=1;
#endif
#include "render/SkinnedVertex.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "rhi/VulkanRhi.hpp"
#include "rhi/VulkanPipelineCache.hpp"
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
#include "animation/PresentedPose.hpp"
#include "assets/AssetDeformation.hpp"
#include "render/StableDepthOrder.hpp"
#include "animation/ExpressionPose.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/CharacterRecordingTransform.hpp"
#include "scenes/CharacterViewFogFeature.hpp"
#include "scenes/RasterPoseTrace.hpp"
#include "scenes/SceneMeshPreparation.hpp"
#include <string_view>
#include "render/MaterialSampling.hpp"
#include "render/MaterialUvGradients.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/IrradianceResource.hpp"
#include "render/IrradianceGridGpuData.hpp"
#include "render/ViewFogGpu.hpp"
#include "render/ViewFogBindingJson.hpp"
#include "render/FogVolumeData.hpp"
#include "scene/DirectionalLightSelection.hpp"
#include "scene/SceneNodeGrouping.hpp"
#include "assets/MaterialData.hpp"
#include "assets/SceneMaterialCache.hpp"
#include "render/SceneViewPreparation.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/MaterialFrame.hpp"
#include "render/ResourceAccessProfile.hpp"
#include "render/ResourceIndexTable.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "render/OutlineMaskLayout.hpp"

#include "render/RenderMath.hpp"
#include "resources/BinaryFile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/RenderSettings.hpp"
#include "render/EnvironmentAsset.hpp"
#include "render/ComputePass.hpp"
#include "render/CascadedShadow.hpp"
#include "scene/TransformParity.hpp"
#include "render/CameraProjection.hpp"
#include "render/ReferenceFmaShader.hpp"
#include "render/StrictFragmentShader.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"

#include <GLFW/glfw3.h>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <unordered_map>

using namespace azurerender::internal;

namespace azurerender {

#include "CharacterMaterialUv.inc"
#include "CharacterComputedMaterialView.inc"
#include "CharacterReferenceSceneDepth.inc"
CharacterSceneRenderer::CharacterSceneRenderer() = default;
CharacterSceneRenderer::~CharacterSceneRenderer() = default;

namespace {

std::vector<std::uint32_t> materialOriginNodes(const LoadedAsset& mesh) {
    std::vector<std::uint32_t> result;
    for(const auto& material:mesh.materials)if(material.nprDiffuse.rimOrigin.present) {
        const auto node=material.nprDiffuse.rimOrigin.node;
        if(node>=mesh.nodes.size())throw std::invalid_argument("Material rim origin node is outside the model");
        result.push_back(node);
    }
    std::sort(result.begin(),result.end());result.erase(std::unique(result.begin(),result.end()),result.end());
    return result;
}

std::uint64_t stableSceneLightId(std::string_view id){
    std::uint64_t result=1469598103934665603ULL;
    for(const unsigned char value:id){result^=value;result*=1099511628211ULL;}
    return result;
}

static_assert(sizeof(AssetVertex) == 27 * sizeof(std::uint32_t));

std::uint64_t materialSourcePixelBytes(const LoadedAsset& asset) {
    std::uint64_t bytes=0;
    for(const auto& material:asset.materials) {
        for(std::size_t i=0;i<static_cast<std::size_t>(AssetMaterial::PixelKind::OutlineMask);++i)
            bytes+=materialPixelLogicalBytes(material,static_cast<AssetMaterial::PixelKind>(i));
        if(material.outlineSurface.present)bytes+=materialPixelLogicalBytes(material,AssetMaterial::PixelKind::OutlineMask);
    }
    return bytes;
}

Vector3 estimateFootPivot(const LoadedAsset& asset) {
    const float height = asset.boundsMax[1] - asset.boundsMin[1];
    const float footBand = asset.boundsMin[1] + height * 0.12F;
    std::vector<float> xCoordinates;
    std::vector<float> zCoordinates;
    xCoordinates.reserve(asset.vertices.size() / 16);
    zCoordinates.reserve(asset.vertices.size() / 16);
    for (const AssetVertex& vertex : asset.vertices) {
        if (vertex.position[1] <= footBand) {
            xCoordinates.push_back(vertex.position[0]);
            zCoordinates.push_back(vertex.position[2]);
        }
    }
    if (xCoordinates.empty()) {
        return {
            (asset.boundsMin[0] + asset.boundsMax[0]) * 0.5F,
            asset.boundsMin[1],
            (asset.boundsMin[2] + asset.boundsMax[2]) * 0.5F,
        };
    }
    const auto median = [](std::vector<float>& values) {
        const std::size_t middle = values.size() / 2;
        std::nth_element(values.begin(), values.begin() + middle, values.end());
        return values[middle];
    };
    return {median(xCoordinates), asset.boundsMin[1], median(zCoordinates)};
}

void appendShowcasePlatform(LoadedAsset& asset, const Vector3& footPivot) {
    constexpr std::uint32_t kSegments = 96;
    const Vector3 boundsCenter = {
        footPivot[0],
        (asset.boundsMin[1] + asset.boundsMax[1]) * 0.5F,
        footPivot[2],
    };
    const float largestExtent = std::max({
        asset.boundsMax[0] - asset.boundsMin[0],
        asset.boundsMax[1] - asset.boundsMin[1],
        asset.boundsMax[2] - asset.boundsMin[2],
    });
    const float radius = largestExtent * 0.40F;
    const float topY = asset.boundsMin[1] - largestExtent * 0.004F;
    const float bottomY = topY - largestExtent * 0.050F;

    AssetMaterial platformMaterial;
    platformMaterial.name = "AzureRender_ShowcasePlatform";
    platformMaterial.materialClass = AssetMaterialClass::Showcase;
    platformMaterial.materialFeatures = 0;
    platformMaterial.materialProfileVersion = 1;
    platformMaterial.materialProfileExplicit = true;
    platformMaterial.baseColorWidth = 2;
    platformMaterial.baseColorHeight = 2;
    platformMaterial.baseColorPixels = {
        38, 50, 66, 255, 38, 50, 66, 255,
        38, 50, 66, 255, 38, 50, 66, 255,
    };
    platformMaterial.normalTexturePresent = false;
    platformMaterial.normalWidth = 2;
    platformMaterial.normalHeight = 2;
    platformMaterial.normalPixels = {
        128, 128, 255, 255, 128, 128, 255, 255,
        128, 128, 255, 255, 128, 128, 255, 255,
    };
    platformMaterial.metallicRoughnessWidth = 2;
    platformMaterial.metallicRoughnessHeight = 2;
    platformMaterial.metallicRoughnessPixels = {
        255, 210, 28, 255, 255, 210, 28, 255,
        255, 210, 28, 255, 255, 210, 28, 255,
    };
    platformMaterial.specularEmissiveWidth = 2;
    platformMaterial.specularEmissiveHeight = 2;
    platformMaterial.specularEmissivePixels = {
        0, 0, 0, 96, 0, 0, 0, 96,
        0, 0, 0, 96, 0, 0, 0, 96,
    };
    platformMaterial.styleMaskWidth = 2;
    platformMaterial.styleMaskHeight = 2;
    platformMaterial.styleMaskPixels.assign(16, 0);
    for (std::size_t alpha = 3; alpha < 16; alpha += 4) {
        platformMaterial.styleMaskPixels[alpha] = 255;
    }
    platformMaterial.matcapWidth = 2;
    platformMaterial.matcapHeight = 2;
    platformMaterial.matcapPixels = platformMaterial.styleMaskPixels;
    platformMaterial.hairDataWidth = 2;
    platformMaterial.hairDataHeight = 2;
    platformMaterial.hairDataPixels.assign(16, 128);
    platformMaterial.showcasePlatform = 1.0F;
    platformMaterial.doubleSided = true;

    const std::uint32_t materialIndex =
        static_cast<std::uint32_t>(asset.materials.size());
    asset.materials.push_back(std::move(platformMaterial));
    const std::uint32_t firstVertex =
        static_cast<std::uint32_t>(asset.vertices.size());
    const std::uint32_t firstIndex =
        static_cast<std::uint32_t>(asset.indices.size());

    asset.vertices.push_back({
        {boundsCenter[0], topY, boundsCenter[2]},
        {0.0F, 1.0F, 0.0F},
        {1.0F, 0.0F, 0.0F, 1.0F},
        {0.5F, 0.5F},
    });
    constexpr float kTwoPi = 6.28318530717958647692F;
    for (std::uint32_t segment = 0; segment < kSegments; ++segment) {
        const float angle =
            kTwoPi * static_cast<float>(segment)
            / static_cast<float>(kSegments);
        const float cosine = std::cos(angle);
        const float sine = std::sin(angle);
        asset.vertices.push_back({
            {
                boundsCenter[0] + cosine * radius,
                topY,
                boundsCenter[2] + sine * radius,
            },
            {0.0F, 1.0F, 0.0F},
            {1.0F, 0.0F, 0.0F, 1.0F},
            {cosine * 0.5F + 0.5F, sine * 0.5F + 0.5F},
        });
    }
    for (std::uint32_t segment = 0; segment < kSegments; ++segment) {
        const std::uint32_t next = (segment + 1) % kSegments;
        asset.indices.push_back(firstVertex);
        asset.indices.push_back(firstVertex + 1 + next);
        asset.indices.push_back(firstVertex + 1 + segment);
    }

    const std::uint32_t sideFirst =
        static_cast<std::uint32_t>(asset.vertices.size());
    for (std::uint32_t segment = 0; segment < kSegments; ++segment) {
        const float angle =
            kTwoPi * static_cast<float>(segment)
            / static_cast<float>(kSegments);
        const float cosine = std::cos(angle);
        const float sine = std::sin(angle);
        const float u =
            static_cast<float>(segment) / static_cast<float>(kSegments);
        for (const float y : {topY, bottomY}) {
            asset.vertices.push_back({
                {
                    boundsCenter[0] + cosine * radius,
                    y,
                    boundsCenter[2] + sine * radius,
                },
                {cosine, 0.0F, sine},
                {-sine, 0.0F, cosine, 1.0F},
                {u, y == topY ? 0.0F : 1.0F},
            });
        }
    }
    for (std::uint32_t segment = 0; segment < kSegments; ++segment) {
        const std::uint32_t next = (segment + 1) % kSegments;
        const std::uint32_t top = sideFirst + segment * 2;
        const std::uint32_t bottom = top + 1;
        const std::uint32_t nextTop = sideFirst + next * 2;
        const std::uint32_t nextBottom = nextTop + 1;
        asset.indices.insert(
            asset.indices.end(),
            {top, nextTop, bottom, bottom, nextTop, nextBottom});
    }

    if(!asset.texcoord1.empty())asset.texcoord1.resize(asset.vertices.size(),{0,0});
    if(!asset.vertexColors.empty())asset.vertexColors.resize(asset.vertices.size(),{1,1,1,1});
    asset.primitives.push_back({
        firstIndex,
        static_cast<std::uint32_t>(asset.indices.size()) - firstIndex,
        materialIndex,
        {boundsCenter[0], (topY + bottomY) * 0.5F, boundsCenter[2]},
    });
}

constexpr std::array<const char*, 10> kMaterialClassShortNames = {
    "GENERIC", "SKIN", "FACE", "HAIR", "FABRIC", "METAL",
    "EYE", "OVERLAY", "SHOWCASE", "OTHER",
};

}  // namespace

SceneRendererCapabilities CharacterSceneRenderer::capabilities() const {
    SceneRendererCapabilities caps;
    caps.requiresSceneDepth = true;
    caps.requiresSceneNormal = true;
    caps.supportsProjectionOffset=true;
    caps.supportsMotionVectors=true;
    caps.supportsMultisampleShading=true;
    caps.supportsMaterialDisplayTransform=true;
    caps.supportsMaterialLightingReception=true;
    caps.supportsNprRampComposition=true;
    caps.supportsMaterialCoverage=true;
    caps.supportsReferenceCamera=true;
    caps.diagnosticViewNames = {
        "Beauty",
        "World Normal",
        "Internal Outline",
        "Shadow Map",
        "Depth",
    };
    return caps;
}

void CharacterSceneRenderer::initializeLoad(const RenderContext& context, bool blocking) {
    sceneTransforms_.clear();
    const auto prepareStart=std::chrono::steady_clock::now();
    loadTimings_={};decodedMaterialPixelBytes_=0;
    shadowCascadeResolution_=context.shadowMapSize/2;
    allocator_ = context.allocator;
    if (allocator_ == nullptr) {
        throw std::runtime_error(
            "RenderContext must carry the engine GPU allocator");
    }
    rhi_ = context.rhi;
    if (rhi_ == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine RHI");
    }
    auto* preparation = context.sceneViewPreparation;
    sharesSceneTextures_ = preparation != nullptr;
    materialTextureCache_ = preparation ? preparation->textures(*allocator_, *rhi_)
        : std::make_shared<SampledTextureCache>(*allocator_, *rhi_);
    const auto initialTextureStats = materialTextureCache_->statistics();
    materialPixelPool_=std::make_unique<ImmutableBytePool>();
    bindlessTextures_ = context.bindlessTextures;
    cullingEnabled_ = context.cullingEnabled;
    computeIblEnabled_ = context.rgba16fStorageImage;
    computeSkinningEnabled_ = context.computeSkinning;
    shaderDirectory_ = context.shaderDirectory;
    qaInstanceCount_ = std::max(context.qaInstanceCount, 1U);
    renderSettings_ = context.renderSettings;
    referenceCameraPrepared_=context.referenceCameraPrograms||context.referenceSceneDepthPrograms||context.referenceSceneVisibilityPrograms
        ||context.referenceSceneObjectVisibilityPrograms
        ||(renderSettings_->cameraView&&renderSettings_->cameraView->referenceCalibration.has_value());
    faceSdfPrepared_=renderSettings_->faceSdfFeature;platformPrepared_=renderSettings_->showcasePlatformFeature;
    faceSdfTextureCount_=0;
    gpuCullingEnabled_ = context.gpuCulling;
    visibilityPrototype_ = context.visibilityPrototype && context.gpuCulling;
    multiDrawIndirect_ = context.multiDrawIndirect;
    maxDrawIndirectCount_ = std::max(1U, context.maxDrawIndirectCount);
    rampAtlasPath_ = context.rampAtlasPath;
    environmentSource_ = context.environment;
    shadowImageView_ = context.shadowImageView;
    shadowSampler_ = context.shadowSampler;

    // Load and validate the glTF asset (mirrors the former application init).
    if (context.scene.resources.empty()) {
        throw std::runtime_error("Scene must reference at least one asset");
    }
    scene_ = context.scene;
    sceneWorldCoordinates_ = context.sceneWorldCoordinates;
    const std::string resolvedAssetPath = context.scene.resources[0].path;
    asset_ = context.preparedMeshes && context.preparedMeshes->count(std::filesystem::u8path(resolvedAssetPath).lexically_normal().generic_u8string())
        ? *context.preparedMeshes->at(std::filesystem::u8path(resolvedAssetPath).lexically_normal().generic_u8string()) : loadGltfAsset(resolvedAssetPath);
    for (const AssetMaterial& material : asset_.materials) {
        if (!faceSdfPrepared_||!material.faceSdf.present) {
            continue;
        }
        if (faceSdfHeadNode_.has_value()
            && *faceSdfHeadNode_ != material.faceSdf.headNode) {
            throw std::runtime_error(
                "Face SDF materials must share one headNode");
        }
        faceSdfHeadNode_ = material.faceSdf.headNode;
        azurerender::RuntimeDiagnostics::instance().print(
            "asset",
            "Face SDF: material=" + material.name
                + ", texture=" + std::to_string(material.faceSdf.width) + 'x'
                + std::to_string(material.faceSdf.height)
                + ", headNode=" + material.faceSdf.headNodeName
                + ", schemaVersion=" + std::to_string(material.faceSdf.schemaVersion));
    }
    if (faceSdfHeadNode_.has_value()
        && *faceSdfHeadNode_ < asset_.nodeWorldMatrices.size()) {
        const auto& head = asset_.nodeWorldMatrices[*faceSdfHeadNode_];
        const Vector3 bindX = normalize({head[0], head[1], head[2]});
        const Vector3 bindY = normalize({head[4], head[5], head[6]});
        const Vector3 bindZ = normalize({head[8], head[9], head[10]});
        faceSdfBindBasis_ = {
            bindX[0], bindX[1], bindX[2],
            bindY[0], bindY[1], bindY[2],
            bindZ[0], bindZ[1], bindZ[2],
        };
        azurerender::RuntimeDiagnostics::instance().print(
            "asset", "Face SDF light frame: evaluated per instance");
    }
    footPivot_ = estimateFootPivot(asset_);
    if(platformPrepared_)appendShowcasePlatform(asset_, footPivot_);
    azurerender::RuntimeDiagnostics::instance().print(
        "asset",
        "Turntable foot pivot: [" + std::to_string(footPivot_[0]) + ", "
            + std::to_string(footPivot_[1]) + ", "
            + std::to_string(footPivot_[2]) + "]");
    azurerender::RuntimeDiagnostics::instance().print(
        "asset", "Asset path: " + resolvedAssetPath);
    azurerender::RuntimeDiagnostics::instance().print(
        "asset",
        "Loaded asset: " + std::to_string(asset_.vertices.size())
            + " vertices, " + std::to_string(asset_.indices.size())
            + " indices, " + std::to_string(asset_.primitives.size())
            + " primitives, " + std::to_string(asset_.materials.size())
            + " materials");
    azurerender::RuntimeDiagnostics::instance().print(
        "asset", "Material Class v1 inventory:");
    for (std::size_t index = 0; index < asset_.materials.size(); ++index) {
        const AssetMaterial& material = asset_.materials[index];
        std::stringstream inventory;
        inventory << "  [" << index << "] " << material.name
                  << " -> " << assetMaterialClassName(material.materialClass)
                  << ", flags=0x" << std::hex << material.materialFeatures
                  << std::dec
                  << (material.materialProfileExplicit
                      ? ", source=asset-extras"
                      : ", source=fallback/inferred");
        azurerender::RuntimeDiagnostics::instance().print(
            "asset", inventory.str());
    }
    std::stringstream skinning;
    skinning << "Skinning: "
             << (asset_.hasSkin ? "enabled" : "static fallback")
             << ", " << asset_.jointMatrices.size() << " joint matrices"
             << ", " << asset_.morphTargetCount << " Morph targets";
    azurerender::RuntimeDiagnostics::instance().print("asset", skinning.str());
    azurerender::RuntimeDiagnostics::instance().print(
        "asset",
        "Morph weights: "
            + std::to_string(renderSettings_->morphWeights[0]) + ", "
            + std::to_string(renderSettings_->morphWeights[1]));
    std::string animationLine = "Animations: "
        + std::to_string(asset_.animations.size());
    if (!asset_.animations.empty()) {
        const auto& animation = asset_.animations.front();
        animationLine += " (playing \"" + animation.name + "\", "
            + std::to_string(animation.endTime - animation.startTime)
            + " s loop)";
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "asset", animationLine);
    animationIndex_ = 0;
    animationTime_ = 0.0F;
    animationPlaying_ = true;

    const scene::ResourceLayout layout(scene_);
    loadedResourceMeshKeys_=layout.identities;
    SceneMaterialCache localMaterials(*materialPixelPool_);
    auto& sceneMaterials = preparation ? preparation->materials() : localMaterials;
    const auto initialMaterialHits = sceneMaterials.hits;
    const auto predecodedProfiles = context.preparedMeshes
        ? predecodeMaterialProfiles(sceneMaterials, layout.paths, layout.materials, *context.preparedMeshes) : 0;
    applyMaterialBindings(asset_,layout.materials.at(0),&sceneMaterials);
    jointBounds_.clear();jointBounds_.push_back(JointBounds::build(asset_));
    const auto enqueue=[this](std::string label,double& elapsed,std::function<void()> action,bool alwaysReport=false) {
        loadJobs_.push_back([label=std::move(label),&elapsed,action=std::move(action),alwaysReport] {
            const auto start=std::chrono::steady_clock::now();action();
            const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            elapsed+=ms;
            if(alwaysReport||ms>=1000)RuntimeDiagnostics::instance().info("render","Scene load "+label+": "+std::to_string(ms)+" ms");
        });
    };
    enqueue("mesh 0",loadTimings_.meshUploadMs,[this]{createVertexBuffer();});
    const auto materials=[this,&enqueue](LoadedAsset& mesh,std::vector<GpuMaterial>& gpu,std::size_t key){
        gpu.resize(mesh.materials.size());
        for(auto& material:mesh.materials)prepareMaterialPixels(material,*materialPixelPool_);
        for(std::size_t index=0;index<mesh.materials.size();++index)for(unsigned slot=0;slot<kMaterialTextureSlots;++slot)
            enqueue("material resource="+std::to_string(key)+" material="+std::to_string(index)+" slot="+std::to_string(slot),
                loadTimings_.materialUploadMs,[this,&mesh,&gpu,index,slot]{uploadMaterialTexture(mesh,gpu,index,slot);});
    };
    materials(asset_,gpuMaterials_,0);
    decodedMaterialPixelBytes_=materialSourcePixelBytes(asset_);
    enqueue("shared textures",loadTimings_.sharedTexturesMs,[this]{createTexture(false);},true);
    std::uint32_t textureBase=kSharedTextureSlots+kMaterialTextureSlots*static_cast<std::uint32_t>(asset_.materials.size());
    std::size_t materialBase=asset_.materials.size();
    std::vector<double> decodeTimes(layout.paths.size() - 1);
    double prepareAdditionalMs = 0;
    const auto loadAdditional = [&](std::size_t index) -> LoadedAsset {
        const auto& path = layout.paths.at(index + 1);
        if (context.preparedMeshes) {
            const auto prepared = context.preparedMeshes->find(path);
            if (prepared != context.preparedMeshes->end()) return *prepared->second;
        }
        const auto start = std::chrono::steady_clock::now();
        auto mesh = loadGltfAsset(path);
        decodeTimes[index] = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        return mesh;
    };
    const auto prepareAdditional = [&](std::size_t index, LoadedAsset mesh) {
        const auto start = std::chrono::steady_clock::now();
        const auto key = index + 1;
        auto resource = std::make_unique<AdditionalResource>();
        resource->path = layout.paths.at(key);
        resource->asset = std::move(mesh);
        applyMaterialBindings(resource->asset,layout.materials.at(key),&sceneMaterials);
        resource->textureBase=textureBase;resource->globalMaterialBase=materialBase;
        textureBase+=kMaterialTextureSlots*static_cast<std::uint32_t>(resource->asset.materials.size());materialBase+=resource->asset.materials.size();
        auto* item=resource.get();jointBounds_.push_back(JointBounds::build(item->asset));
        decodedMaterialPixelBytes_+=materialSourcePixelBytes(item->asset);
        enqueue("mesh "+std::to_string(key),loadTimings_.meshUploadMs,[this,item]{createMeshBuffers(item->asset,item->vertexBuffer,item->indexBuffer,item->vertexColorBuffer);});
        materials(item->asset,item->gpuMaterials,key);additionalResources_.push_back(std::move(resource));
        if(key%16==0||key+1==layout.paths.size())loadJobs_.push_back([this,key,initialTextureStats] {
            const auto& stats=materialTextureCache_->statistics();
            RuntimeDiagnostics::instance().info("render","Scene material progress: resource="+std::to_string(key)
                +", elapsedMs="+std::to_string(loadTimings_.materialUploadMs)
                +", hashMs="+std::to_string(stats.hashMs-initialTextureStats.hashMs)
                +", mipMs="+std::to_string(stats.mipMs-initialTextureStats.mipMs)
                +", uploadMs="+std::to_string(stats.uploadMs-initialTextureStats.uploadMs)
                +", transferredBytes="+std::to_string(stats.transferredPixelBytes-initialTextureStats.transferredPixelBytes)
                +", discardedBytes="+std::to_string(stats.discardedPixelBytes-initialTextureStats.discardedPixelBytes));
        });
        prepareAdditionalMs += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
    };
    // A level can pre-load just its animated meshes. Missing static meshes
    // are still independent reads. Keep fully prepared and staged loads serial.
    const bool readAhead = blocking && !context.backgroundPipelinePreparation && preparationWorkers_
        && std::any_of(layout.paths.begin() + 1, layout.paths.end(), [&](const auto& path) {
            return !context.preparedMeshes || !context.preparedMeshes->count(path);
        });
    prepareSceneMeshes(layout.paths.size() - 1, readAhead ? preparationWorkers_ : nullptr,
                       loadAdditional, prepareAdditional);
    double decodeSumMs = 0;
    for (double duration : decodeTimes) decodeSumMs += duration;
    RuntimeDiagnostics::instance().info("render", "Additional scene meshes: count="
        + std::to_string(decodeTimes.size()) + ", readAhead=" + std::to_string(readAhead)
        + ", decodeSumMs=" + std::to_string(decodeSumMs)
        + ", prepareMs=" + std::to_string(prepareAdditionalMs));
    const auto hasProjection=[](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(),mesh.materials.end(),[](const AssetMaterial& material){return material.outlineSurface.present;});
    };
    outlineProjectionEnabled_=hasProjection(asset_);
    for(const auto& resource:additionalResources_)outlineProjectionEnabled_|=hasProjection(resource->asset);
    if(outlineProjectionEnabled_)enqueue("outline projection",loadTimings_.materialUploadMs,[this,context] {
        std::vector<LoadedAsset*> meshes{&asset_};
        for(auto& resource:additionalResources_)meshes.push_back(&resource->asset);
        for(auto* mesh:meshes)for(auto& material:mesh->materials)if(material.outlineSurface.present)
            restoreMaterialPixel(material,AssetMaterial::PixelKind::OutlineMask);
        const auto data=buildOutlineProjectionData(meshes,context.descriptorLimits.maxStorageBufferRange);
        outlineProjection_=std::make_unique<OutlineProjectionResources>(*allocator_,context.descriptorLimits.maxStorageBufferRange);
        outlineProjection_->initialize(data,*materialTextureCache_);
    });
    // The full material inventory must fit an ordinary descriptor layout.
    // Combined image samplers consume both sampler and sampled-image limits;
    // The fragment stage also carries one uniform and six storage buffers.
    const std::uint64_t indexedSlots = kSharedTextureSlots
        + std::uint64_t{kMaterialTextureSlots} * totalMaterialCount();
    probeFieldActive_=scene_.reflectionProbe.field.has_value()&&!scene_.reflectionProbe.texture.empty();
    scene_.viewFog.validate();
    const std::uint32_t fogSlots=scene_.viewFog.enabled?1U:0U;
    if(fogSlots&&!rhi_->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT,true))
        throw std::runtime_error("View fog requires linear RGBA16F sampling");
    const auto& limits = context.descriptorLimits;
    if((limits.maxPerStageDescriptorStorageBuffers&&limits.maxPerStageDescriptorStorageBuffers<(probeFieldActive_?7U:6U)+fogSlots)
        ||(limits.maxDescriptorSetStorageBuffers&&limits.maxDescriptorSetStorageBuffers<(outlineProjectionEnabled_?12U:11U)+(probeFieldActive_?1U:0U)+fogSlots))
        throw std::runtime_error("Scene storage buffers cannot fit the selected material layout");
    irradianceBufferBudget_=limits.maxStorageBufferRange;
    DeviceCapabilities capabilities;
    capabilities.descriptorIndexingSupported=context.bindlessTextures;
    capabilities.descriptorIndexingEnabled=context.bindlessTextures;
    capabilities.limits=limits;
    irradianceClipmapActive_=!scene_.irradianceVolume.asset.empty()
        &&readIrradianceResourceKind(std::filesystem::u8path(scene_.irradianceVolume.asset))==IrradianceResourceKind::Clipmap;
    const std::uint32_t irradianceSlots=irradianceClipmapActive_?6U:0U;
    ResourceAccessRequirements requirements{indexedSlots+5+irradianceSlots+2*fogSlots,16+irradianceSlots+2*fogSlots,7+(probeFieldActive_?1U:0U)+fogSlots};
    requirements.separateImageSlots=requirements.fixedSeparateImageSlots=1;
    requirements.separateSamplerSlots=requirements.fixedSeparateSamplerSlots=1;
    requirements.fragmentColorAttachments=sceneColorAttachmentCount(context);
    requirements.vertexCombinedImageSamplers=outlineProjectionEnabled_?totalMaterialCount():0;
    requirements.fixedVertexCombinedImageSamplers=outlineProjectionEnabled_?1:0;
    requirements.vertexBuffers=outlineProjectionEnabled_?7:6;
    requirements.descriptorSetBuffers=(outlineProjectionEnabled_?13U:12U)+(probeFieldActive_?1U:0U)+fogSlots;
    auto access=ResourceAccessProfile::select(capabilities,requirements);
    auto objectRequirements=requirements;
    objectRequirements.sampledImageSlots+=3;objectRequirements.fixedSampledImageSlots+=3;
    objectRequirements.separateImageSlots+=3;objectRequirements.fixedSeparateImageSlots+=3;
    const auto objectAccess=ResourceAccessProfile::select(capabilities,objectRequirements);
    const bool objectRequested=std::any_of(scene_.nodes.begin(),scene_.nodes.end(),[](const auto& node){return node.objectShadow&&node.objectShadow->enabled;});
    objectShadowMaxDimension_=limits.maxImageDimension2D;
    const bool objectFormat=rhi_->supportsSampledImage(VK_FORMAT_D16_UNORM,true)
        &&(!objectShadowMaxDimension_||objectShadowMaxDimension_>=ObjectShadowAtlas::kWidth);
    if(objectRequested){
        if(!objectFormat||objectAccess.mode==ResourceAccessMode::Unsupported)
            throw std::runtime_error("Object shadows require sampled D16, a 4096 atlas and three additional sampled-image slots: "+objectAccess.diagnostic);
        access=objectAccess;
    }
    objectShadowPrepared_=objectFormat&&objectAccess.mode!=ResourceAccessMode::Unsupported&&objectAccess.mode==access.mode;
    if(access.mode==ResourceAccessMode::Unsupported) throw std::runtime_error(access.diagnostic);
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    auto radianceRequirements=objectShadowPrepared_?objectRequirements:requirements;
    if(kSurfaceRadianceDiagnostics){++radianceRequirements.fragmentBuffers;++radianceRequirements.descriptorSetBuffers;}
    if(kSurfaceRadianceFrameSelection){++radianceRequirements.fragmentBuffers;++radianceRequirements.descriptorSetBuffers;
        ++radianceRequirements.sampledImageSlots;++radianceRequirements.fixedSampledImageSlots;}
    radianceRequirements.sampledImageSlots+=4;radianceRequirements.fixedSampledImageSlots+=4;
    radianceRequirements.fragmentColorAttachments=std::max<std::uint64_t>(6,radianceRequirements.fragmentColorAttachments);
    const auto plainOrdinary=[](const LoadedAsset& mesh){return std::any_of(mesh.primitives.begin(),mesh.primitives.end(),[&](const AssetPrimitive& primitive){
        if(!primitive.indexCount||primitive.materialIndex>=mesh.materials.size())return false;
        const auto& material=mesh.materials[primitive.materialIndex];
        return ordinaryOpaqueMaterial(material)&&!extendedMaterialLighting(material)&&!material.coverageTexture.present;});};
    bool hasRadianceMaterial=plainOrdinary(asset_);for(const auto& resource:additionalResources_)hasRadianceMaterial|=plainOrdinary(resource->asset);
    surfaceRadianceCapable_=hasRadianceMaterial&&context.fragmentPrimitiveIdentity&&context.fragmentQuadControl&&limits.maxColorAttachments>=6
        &&context.renderSettings&&context.renderSettings->sceneLightingEnabled
        &&ResourceAccessProfile::select(capabilities,radianceRequirements).mode==access.mode
        &&SurfaceRadianceCache::supported(*rhi_,context.renderExtent,static_cast<unsigned>(kMaxFramesInFlight));
#else
    surfaceRadianceCapable_=false;
#endif
    shadowHistoryCapable_=false;
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    auto historyRequirements=objectShadowPrepared_?objectRequirements:requirements;
    historyRequirements.fragmentBuffers+=3;historyRequirements.descriptorSetBuffers+=3;
    shadowHistoryCapable_=!surfaceRadianceCapable_&&context.fragmentPrimitiveIdentity&&context.fragmentStorageAtomics
        &&context.rasterizationSamples==VK_SAMPLE_COUNT_1_BIT
        &&limits.maxPerStageDescriptorStorageBuffers>=historyRequirements.fragmentBuffers
        &&limits.maxDescriptorSetStorageBuffers>=historyRequirements.descriptorSetBuffers
        &&std::uint64_t(context.renderExtent.width)*context.renderExtent.height*8<=limits.maxStorageBufferRange
        &&96+8*std::max<std::uint64_t>(qaInstanceCount_,scene_.nodes.size())<=limits.maxStorageBufferRange
        &&ResourceAccessProfile::select(capabilities,historyRequirements).mode==access.mode
        &&ShadowHistoryCache::fits(context.renderExtent,2,1);
#endif
    bindlessTextures_ = access.mode==ResourceAccessMode::Indexed;
    opaqueRadianceCapable_ = false;
#if !defined(AZURE_SURFACE_RADIANCE_PROGRAMS) && !defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (context.physicalDevice && context.fragmentStorageAtomics && context.fragmentPrimitiveIdentity
        && bindlessTextures_ && objectShadowPrepared_ && irradianceClipmapActive_ && probeFieldActive_
        && context.renderSettings && context.renderSettings->sceneLightingEnabled
        && context.renderSettings->screenSpaceReflection.enabled && context.displayMaskEnabled
        && !referenceCameraPrepared_) {
        auto cacheRequirements = objectRequirements;
        ++cacheRequirements.fragmentBuffers;
        ++cacheRequirements.descriptorSetBuffers;
        opaqueRadianceCapable_ = limits.maxPerStageDescriptorStorageBuffers >= cacheRequirements.fragmentBuffers
            && limits.maxDescriptorSetStorageBuffers >= cacheRequirements.descriptorSetBuffers
            && ResourceAccessProfile::select(capabilities,cacheRequirements).mode == access.mode;
    }
#endif
    azurerender::RuntimeDiagnostics::instance().info(
        "render", "Character texture access: "
            + std::string(bindlessTextures_ ? "indexed" : "fixed")
            + ", requested slots=" + std::to_string(indexedSlots)
            + ", stage sampler limit="
            + std::to_string(limits.maxPerStageDescriptorSamplers));
    const bool referenceObjectRaster=referenceObjectVisibilityRequested(context);
    enqueue("buffers",loadTimings_.buffersMs,[this,referenceObjectRaster,maximumSamplerLodBias=limits.maxSamplerLodBias]{
        loadedBindPoses_.clear();loadedBindPoses_.reserve(additionalResources_.size()+1);
        loadedBindPoses_.push_back(std::make_shared<const AssetPose>(bindAnimationPose(asset_)));
        for(const auto& resource:additionalResources_)loadedBindPoses_.push_back(std::make_shared<const AssetPose>(bindAnimationPose(resource->asset)));
        loadedAnimations_.clear();loadedAnimations_.reserve(additionalResources_.size()+1);
        loadedAnimations_.emplace_back(asset_);
        for(const auto& resource:additionalResources_)loadedAnimations_.emplace_back(resource->asset);
        createUniformBuffers(referenceObjectRaster,maximumSamplerLodBias);createJointBuffers();
        if(scene_.viewFog.enabled)viewFog_=std::make_unique<ViewFogFeature>(*rhi_,scene_.viewFog,static_cast<unsigned>(kMaxFramesInFlight),shaderDirectory_);
    },true);
    enqueue("skinning",loadTimings_.skinningMs,[this]{createComputeSkinningResources();createOitIndexBuffers();},true);
    enqueue("descriptors",loadTimings_.descriptorsMs,[this,context]{createOverlayDepth(context);if(objectShadowPrepared_){objectShadowAtlas_=std::make_unique<ObjectShadowAtlas>(*rhi_);objectShadowAtlas_->initialize();}for(auto& bounds:shadowBounds_){bounds=std::make_unique<ShadowTileBounds>(*rhi_);bounds->initialize(readBinaryFile(shaderDirectory_+(kShadowBoundsTilesPerGroup==8?"/shadow_bounds_batch.comp.spv":"/shadow_bounds.comp.spv")),shadowImageView_,shadowSampler_,context.shadowMapSize,objectShadowPrepared_?kObjectShadowCapacity:0,kShadowBoundsTilesPerGroup);}createDescriptorSetLayout();createDescriptorPool();createDescriptorSets();},true);
    if (context.backgroundPipelinePreparation) {
        graphicsPreparationContext_ = context;
        graphicsPreparationContext_->sceneViewPreparation = nullptr;
    } else {
        // Keep the synchronous load job atomic and retain its aggregate timing.
        enqueue("pipelines", loadTimings_.pipelinesMs, [this, context] {
            const auto phase = [](const char* name, auto&& action) {
                auto& log = RuntimeDiagnostics::instance();
                const std::string label = std::string("Scene load phase ") + name;
                log.info("render", label + " begin");
                const auto start = std::chrono::steady_clock::now();
                const auto elapsed = [&] {
                    return std::to_string(std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start).count()) + " ms";
                };
                try {
                    action();
                } catch (...) {
                    log.warning("render", label + " failed after " + elapsed());
                    throw;
                }
                log.info("render", label + " complete: " + elapsed());
            };
            phase("createGraphicsPipeline", [&] { createGraphicsPipeline(context); });
            phase("initializeMotion", [&] { initializeMotion(context); });
            phase("buildSceneState", [&] { buildSceneState(); });
        }, true);
    }
    loadTimings_.cpuPrepareMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-prepareStart).count();
    RuntimeDiagnostics::instance().info("render","Scene load CPU preparation: "+std::to_string(loadTimings_.cpuPrepareMs)
        +" ms, materialPixelBytes="+std::to_string(decodedMaterialPixelBytes_)
        +", reusedProfiles="+std::to_string(sceneMaterials.hits-initialMaterialHits)
        +", predecodedProfiles="+std::to_string(predecodedProfiles));
}

void CharacterSceneRenderer::onLoad(const RenderContext& context){
    while(!prepareLoad(context,std::numeric_limits<double>::max())){}
    RuntimeDiagnostics::instance().info("render","Optional resources: faceSdfTextures="+std::to_string(faceSdfTextureCount_)+", showcasePlatform="+(platformPrepared_?"true":"false"));
}
bool CharacterSceneRenderer::prepareLoad(const RenderContext& context,double budgetMs){
    const auto start=std::chrono::steady_clock::now();
    if (!loadInitialized_) {
        loadInitialized_ = true;
        preparationWorkers_ = context.preparationWorkers;
        initializeLoad(context, budgetMs == std::numeric_limits<double>::max());
    }
    do{
        if(loadJobs_.empty())break;
        auto job=std::move(loadJobs_.front());loadJobs_.pop_front();job();
    }while(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()<budgetMs);
    if (!loadJobs_.empty() || !finishPreparedGraphics())return false;
    if (!sharesSceneTextures_) materialTextureCache_->seal();
    return true;
}
bool CharacterSceneRenderer::finishPreparedGraphics() {
    if (!graphicsPreparationContext_)return true;
    if (!graphicsPreparation_.valid()) {
        graphicsPreparation_ = std::async(std::launch::async, [this, context=*graphicsPreparationContext_]() mutable {
            const auto start=std::chrono::steady_clock::now();
            // A background loader owns its dispatch pool. Render-thread workers
            // may be recording the main view while this view prepares pipelines.
            std::optional<RecordingWorkerPool> workers;
            if (context.preparationWorkers && dynamic_cast<rhi::VulkanRhi*>(rhi_)) {
                const auto available = context.preparationWorkers->recordingThreadCount() - 1;
                workers.emplace(std::min<std::size_t>(available, 2));
            }
            context.preparationWorkers = workers ? &*workers : nullptr;
            createGraphicsPipeline(context);
            loadTimings_.pipelinesMs=std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-start).count();
        });
    }
    if (graphicsPreparation_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
        return false;
    graphicsPreparation_.get();
    initializeMotion(*graphicsPreparationContext_);
    buildSceneState();
    frameRenderSettings_=*graphicsPreparationContext_->renderSettings;
    renderSettings_=&frameRenderSettings_;
    graphicsPreparationContext_.reset();
    return true;
}
bool CharacterSceneRenderer::reuseScene(const RenderContext& context){
    if(referenceDepthRequested(context)!=static_cast<bool>(referenceSceneDepth_))return false;
    if(referenceSceneDepth_&&referenceSceneDepth_->visibilityInputs()!=referenceVisibilityRequested(context))return false;
    if(referenceObjectVisibilityRequested(context)!=static_cast<bool>(referenceObjectVisibility_))return false;
    if(referenceObjectVisibility_&&referenceObjectVisibilityNumerics_!=context.referenceObjectVisibilityNumerics)return false;
    if(!objectShadowPrepared_&&std::any_of(context.scene.nodes.begin(),context.scene.nodes.end(),
        [](const auto& node){return node.objectShadow&&node.objectShadow->enabled;}))return false;
    if(scene_.reflectionProbe.texture!=context.scene.reflectionProbe.texture)return false;
    if(scene_.reflectionProbe.field.has_value()!=context.scene.reflectionProbe.field.has_value())return false;
    if(scene_.reflectionProbe.field&&scene_.reflectionProbe.field->gpuRows({1,1,0,0},false)!=context.scene.reflectionProbe.field->gpuRows({1,1,0,0},false))return false;
    if(scene_.irradianceVolume.asset!=context.scene.irradianceVolume.asset
        ||scene_.irradianceVolume.variants!=context.scene.irradianceVolume.variants)return false;
    if(nlohmann::json(scene_.viewFog)!=nlohmann::json(context.scene.viewFog))return false;
    if(context.renderSettings->faceSdfFeature!=faceSdfPrepared_||context.renderSettings->showcasePlatformFeature!=platformPrepared_)return false;
    const scene::ResourceLayout layout(context.scene);
    if(scene::ResourceLayout(scene_).keys!=layout.keys)return false;
    auto identities=layout.identities;
    scene_=context.scene;loadedResourceMeshKeys_=std::move(identities);
    cachedMeshFrameInfo_.clear();
    cachedNodeLayoutValid_ = false;
    transparentMeshCacheValid_ = false;
    animationIndex_=0;animationTime_=0;++temporalSceneGeneration_;temporalView_.clear();motionPoses_.clear();return true;
}

void CharacterSceneRenderer::onSwapchainRecreate(
    const RenderContext& context) {
    temporalView_.clear();
    motionPoses_.clear();motionPass_.reset();
    gpuTransparentSort_.reset();gpuTransparentTickets_={};gpuTransparentAttempted_=false;gpuTransparentFallback_.clear();
    renderSettings_ = context.renderSettings;
    // The scene render pass is recreated by the engine; the character
    // pipelines reference it and must be rebuilt.
    destroyGraphicsPipelinesForRecreate();
    destroyOverlayDepth();createOverlayDepth(context);
    if(descriptorPool_!=VK_NULL_HANDLE)rhi_->destroyDescriptorPool(descriptorPool_);
    createDescriptorPool();createDescriptorSets();
    createGraphicsPipeline(context);
    initializeMotion(context);
}

void CharacterSceneRenderer::onViewportResize(const RenderContext& context) {
    // Optional targets can choose different attachment formats or become available
    // under a different pixel budget. Re-evaluate their full resource profile.
    if (context.sceneRenderPass!=defaultIsolationRenderPass_ ||
        context.rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT || snapshotMultisampling_ ||
        surfaceRadianceCapable_ || shadowHistoryCapable_ || referenceSceneDepth_ ||
        referenceObjectVisibility_ || referenceDepthRequested(context) ||
        referenceObjectVisibilityRequested(context) || screenReflectionPrepared() ||
        (context.renderSettings && context.renderSettings->screenSpaceReflection.enabled)) {
        onSwapchainRecreate(context);
        return;
    }
    temporalView_.clear();
    motionPoses_.clear();
    motionPass_.reset();
    gpuTransparentSort_.reset();
    gpuTransparentTickets_={};
    gpuTransparentAttempted_=false;
    gpuTransparentFallback_.clear();
    renderSettings_=context.renderSettings;
    destroyConservativeOcclusion();
    configureOcclusionExtent(context);
    outlineMaskViewExtent_=context.renderExtent;
    releaseSnapshotAttachments();
    createSnapshotAttachments(context);
    if(singlePassOpaquePrepared_)writeOpaqueSsrResolveDescriptors();
    if(descriptorPool_)rhi_->destroyDescriptorPool(descriptorPool_);
    descriptorPool_=VK_NULL_HANDLE;
    createDescriptorPool();
    createDescriptorSets();
    initializeMotion(context);
}

void CharacterSceneRenderer::updateFrame(const SceneFrameData& frame) {
    if (frame.sceneSnapshot != nullptr) {
        // GPU resources retain their load-time ordering; runtime nodes and
        // lights are refreshed before uniforms, culling and draw snapshots.
        const auto& srcNodes = frame.sceneSnapshot->nodes;
        const std::uint64_t srcGen = frame.sceneSnapshot->layoutGeneration;
        bool sameNodeLayout = scene_.nodes.size() == srcNodes.size();
        if (sameNodeLayout && !(srcGen != 0 && srcGen == cachedSceneLayoutGeneration_)) {
            for (std::size_t i = 0; sameNodeLayout && i < srcNodes.size(); ++i) {
                sameNodeLayout = scene_.nodes[i].id == srcNodes[i].id
                    && scene_.nodes[i].parentId == srcNodes[i].parentId
                    && scene_.nodes[i].resourceId == srcNodes[i].resourceId;
            }
        }
        if (sameNodeLayout) {
            for (std::size_t i = 0; i < srcNodes.size(); ++i) {
                scene_.nodes[i].translation = srcNodes[i].translation;
                scene_.nodes[i].rotation = srcNodes[i].rotation;
                scene_.nodes[i].scale = srcNodes[i].scale;
                scene_.nodes[i].visible = srcNodes[i].visible;
                scene_.nodes[i].objectShadow = srcNodes[i].objectShadow;
            }
            scene_.layoutGeneration = srcGen;
            cachedSceneLayoutGeneration_ = srcGen;
        } else {
            scene_.nodes = srcNodes;
            scene_.layoutGeneration = srcGen;
            cachedSceneLayoutGeneration_ = srcGen;
            cachedNodeLayoutValid_ = false;
        }
        scene_.lights = frame.sceneSnapshot->lights;
        scene_.reflectionProbe = frame.sceneSnapshot->reflectionProbe;
        if(scene_.irradianceVolume.variants!=frame.sceneSnapshot->irradianceVolume.variants)
            throw std::invalid_argument("Irradiance grid changes require reloading scene resources");
        scene_.irradianceVolume = frame.sceneSnapshot->irradianceVolume;
    }
    if (frame.renderSettings != nullptr) {
        frameRenderSettings_ = *frame.renderSettings;
        renderSettings_ = &frameRenderSettings_;
    }
    if(ellipseCoverageNeeded_&&renderSettings_&&(renderSettings_->antiAliasing==3||renderSettings_->antiAliasing==4))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    currentFrame_ = frame.currentFrame;
    if(surfaceRadiance_)surfaceRadiance_->beginStatisticsFrame(static_cast<unsigned>(currentFrame_));
    cameraPosition_ = {frame.cameraPosition[0], frame.cameraPosition[1], frame.cameraPosition[2]};
    cameraTarget_ = {frame.cameraTarget[0], frame.cameraTarget[1], frame.cameraTarget[2]};
    rotationAngle_ = frame.rotationAngle;
    selectedPrimitiveIndex_ = frame.selectedPrimitiveIndex;
    gizmoTranslation_ = {frame.gizmoTranslation[0], frame.gizmoTranslation[1], frame.gizmoTranslation[2]};
    gizmoRotation_ = {frame.gizmoRotation[0], frame.gizmoRotation[1], frame.gizmoRotation[2]};
    gizmoScale_ = {frame.gizmoScale[0], frame.gizmoScale[1], frame.gizmoScale[2]};
    gizmoActive_ = frame.gizmoActive;
    qaIsolationMode_ = frame.qaIsolationMode;
    qaEffectMode_ = frame.qaEffectMode;
    qaEffectEnabled_ = frame.qaEffectEnabled;
    qaHarnessEnabled_ = frame.qaHarnessEnabled;
    updateUniformBuffer(frame);
    if(screenReflectionPrepared())publishScreenReflectionOutput(static_cast<unsigned>(currentFrame_));
    rebuildSceneInstances();
    prepareShadowHistory();
    prepareTransparentIndices();
    prepareConservativeOcclusion();
    prepareRadianceSelection();
    // CPU visibility already participates in this renderer. Preserve stable
    // GPU command slots while omitting known-empty runs from main submission.
    opaqueRecordingSpans_ = visibleSpansByMeshKey_;
    buildSceneState();
    std::vector<std::uint32_t> visibleIndices;
    visibleIndices.reserve(visibleInstances_.size());
    for (const auto* instance : visibleInstances_) visibleIndices.push_back(instance->sourceIndex);
    RecordingBufferSet recordingBuffers;
    if(const auto& occlusion=conservativeFrames_[currentFrame_];occlusion.ticket){
        recordingBuffers.conservativeIndirect=occlusion.commands->output(0).buffer;
        if(occlusion.selectionTicket){recordingBuffers.radianceSelectionIndirect=occlusion.selection->output(0).buffer;recordingBuffers.radianceFastOffset=occlusion.selection->fastOffset();}
        recordingBuffers.conservativeOffsets=std::move(conservativeOffsets_);recordingBuffers.conservativeSlots=std::move(conservativeSlots_);
    }
    recordingBuffers.vertices.reserve(meshResourceCount_);
    recordingBuffers.indices.reserve(meshResourceCount_);
    recordingBuffers.multiDrawIndirect = multiDrawIndirect_;
    recordingBuffers.maxDrawIndirectCount = maxDrawIndirectCount_;
    recordingBuffers.transparentPrimitives.resize(transparentPrimitivesByMesh_.size());
    for (std::size_t key = 0; key < transparentPrimitivesByMesh_.size(); ++key) {
        const auto& mesh = key == 0 ? asset_ : additionalResources_[key - 1]->asset;
        for (const auto* primitive : transparentPrimitivesByMesh_[key])
            recordingBuffers.transparentPrimitives[key].push_back(static_cast<std::size_t>(primitive - mesh.primitives.data()));
    }
    for (std::uint32_t key = 0; key < meshResourceCount_; ++key) {
        recordingBuffers.vertices.push_back(renderVertexBuffer(key, static_cast<std::uint32_t>(currentFrame_)).buffer);
        recordingBuffers.indices.push_back(renderIndexBuffer(key).buffer);
        const auto color=key==0?vertexColorBuffer_.buffer:additionalResources_[key-1]->vertexColorBuffer.buffer;
        recordingBuffers.vertexColors.push_back(color?color:whiteVertexColorBuffer_.buffer);
    }
    if(gpuTransparentTickets_[currentFrame_])recordingBuffers.transparentIndices=gpuTransparentSort_->indices(static_cast<unsigned>(currentFrame_)).buffer;
    else if (!oitIndexBuffers_.empty()) recordingBuffers.transparentIndices = oitIndexBuffers_[currentFrame_].buffer;
    std::vector<std::vector<std::array<std::uint32_t,3>>> shadowViews(shadowCascadeFrusta_.size());
    for (std::size_t c = 0; c < shadowCascadeFrusta_.size(); ++c) {
        auto& spans = shadowViews[c];
        const std::uint8_t bit = static_cast<std::uint8_t>(1U << c);
        for (std::size_t slot = 0; slot < sceneInstances_.size(); ++slot) {
            const auto& instance = sceneInstances_[slot];
            if (cullingEnabled_ && (instanceShadowCascadeMasks_[slot] & bit) == 0) continue;
            if (!spans.empty() && spans.back()[0] == instance.meshKey
                && std::uint64_t(spans.back()[1]) + spans.back()[2] == instance.sourceIndex)
                ++spans.back()[2];
            else spans.push_back({instance.meshKey, instance.sourceIndex, 1});
        }
    }
    std::vector<std::vector<float>> nodeOpacities;
    const bool fade = !frame.fadingTarget.empty() && frame.targetOpacity < 1.F;
    bool anyNonUnitOpacity = fade;
    for (const auto& instance : sceneInstances_) {
        const auto& opacities = instancePoses_.at(instance.sourceIndex).pose->nodeWorldOpacities;
        for (const float opacity : opacities) {
            if (opacity != 1.0F) { anyNonUnitOpacity = true; break; }
        }
        if (anyNonUnitOpacity) break;
    }
    if (anyNonUnitOpacity) {
        nodeOpacities.reserve(sceneInstances_.size());
        for (const auto& instance : sceneInstances_) {
            nodeOpacities.push_back(instancePoses_.at(instance.sourceIndex).pose->nodeWorldOpacities);
            if (fade && instance.nodeId == frame.fadingTarget)
                for (float& opacity : nodeOpacities.back())
                    opacity *= std::clamp(frame.targetOpacity,0.F,1.F);
        }
    }
    prepareOutlineMaskResources(nodeOpacities,recordingBuffers);
    instanceSnapshot_ = std::make_shared<const SceneInstanceSnapshot>(
        std::move(sceneInstances_), std::move(visibleIndices), std::move(opaqueRecordingSpans_),
        std::move(visibleShadowSpansByMeshKey_), std::move(indirectInstanceOffsets_), std::move(transparentIndexOffsets_), std::move(visibleSpansByMeshKey_), *renderSettings_,
        (!singlePassOpaqueActive_ || visibilityPrototype_) && gpuCullingFrames_[currentFrame_] ? gpuCullingFrames_[currentFrame_]->output().buffer : VK_NULL_HANDLE, static_cast<std::uint32_t>(currentFrame_),
        RecordingGizmoState{selectedPrimitiveIndex_, gizmoActive_, gizmoTranslation_, gizmoRotation_, gizmoScale_}, std::move(recordingBuffers),std::move(shadowViews),std::move(nodeOpacities),std::move(objectShadowPages_),materialOriginInstances_,singlePassOpaqueActive_);
    visibleInstances_.clear();
    prepareMotion();
}

void CharacterSceneRenderer::ensureInstanceCapacity() {
    // The host has retired this frame slot's fence before updateFrame.
    // Grow only its storage; the other slots keep their in-flight buffers.
    VkDeviceSize joints=0,vertices=0,morphBytes=0;
    for(const auto& instance:sceneInstances_){
        const auto& mesh=instance.meshKey==0?asset_:additionalResources_[instance.meshKey-1]->asset;
        joints+=mesh.jointMatrices.size()*sizeof(std::array<float,16>);
        vertices+=mesh.vertices.size()*sizeof(GpuSkinnedVertex);
        morphBytes+=morphGpuMeshes_.at(instance.meshKey).weightCount*sizeof(float);
    }
    if(morphBytes>kMorphGpuBudgetBytes)throw std::runtime_error("Instance morph weights exceed 128 MiB frame budget");
    const std::array<VkDeviceSize,4> required{joints,vertices,sceneInstances_.size()*sizeof(InstanceGpuData),morphBytes};
    const std::array<rhi::GpuBuffer*,4> slots{&jointBuffers_[currentFrame_],
        computeSkinningEnabled_?&skinnedVertexBuffers_[currentFrame_]:nullptr,&instanceBuffers_[currentFrame_],&morphWeightBuffers_[currentFrame_]};
    std::array<rhi::GpuBuffer,4> candidates{};
    try{
        for(unsigned i=0;i<slots.size();++i)if(slots[i]&&required[i]>slots[i]->size){
            const auto growth=std::max(required[i],slots[i]->size+slots[i]->size/2);
            const auto bytes=i==3?std::min<VkDeviceSize>(growth,kMorphGpuBudgetBytes):growth;
            candidates[i]=allocator_->createBuffer(bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
                |(i==1?VK_BUFFER_USAGE_VERTEX_BUFFER_BIT:0),i!=1);
        }
    }catch(...){for(auto& candidate:candidates)allocator_->destroyBuffer(candidate);throw;}
    bool changed=false;
    for(unsigned i=0;i<slots.size();++i)if(candidates[i].buffer){
        allocator_->destroyBuffer(*slots[i]);*slots[i]=candidates[i];changed=true;
        if(i==1)staticSkinningOutputs_.at(currentFrame_).invalidate();
    }
    if(!changed)return;
    if(motionPass_)motionPass_->invalidateBindings(static_cast<std::uint32_t>(currentFrame_));
    const auto count=bindlessTextures_?1:totalMaterialCount();
    for(std::size_t material=0;material<count;++material){
        const auto set=descriptorSets_[currentFrame_*count+material];
        rhi_->writeDescriptorBuffer({set,10,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,jointBuffers_[currentFrame_].buffer,jointBuffers_[currentFrame_].size});
        rhi_->writeDescriptorBuffer({set,13,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,instanceBuffers_[currentFrame_].buffer,instanceBuffers_[currentFrame_].size});
        rhi_->writeDescriptorBuffer({set,22,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphWeightBuffers_[currentFrame_].buffer,morphWeightBuffers_[currentFrame_].size});
        if(computeSkinningEnabled_)rhi_->writeDescriptorBuffer({set,17,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            skinnedVertexBuffers_[currentFrame_].buffer,skinnedVertexBuffers_[currentFrame_].size});
    }
    if(computeSkinningEnabled_)for(std::uint32_t key=0;key<meshResourceCount_;++key){
        const auto set=skinningDescriptorSets_[currentFrame_*meshResourceCount_+key];
        rhi_->writeDescriptorBuffer({set,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,jointBuffers_[currentFrame_].buffer,jointBuffers_[currentFrame_].size});
        rhi_->writeDescriptorBuffer({set,2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,skinnedVertexBuffers_[currentFrame_].buffer,skinnedVertexBuffers_[currentFrame_].size});
        rhi_->writeDescriptorBuffer({set,4,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphWeightBuffers_[currentFrame_].buffer,morphWeightBuffers_[currentFrame_].size});
    }
}
void CharacterSceneRenderer::prepareInstancePoses() {
    ensureInstanceCapacity();
    auto& poseTrace = RasterPoseTrace::instance();
    const bool recordPose = poseTrace.begin();
    constexpr float kPi = 3.14159265358979323846F;
    instancePoses_.clear();
    instancePoses_.reserve(sceneInstances_.size());
    instanceShadowCascadeMasks_.assign(sceneInstances_.size(), 0);
    bindPoseCachedCopies_=0;bindPoseSharedInstances_=0;
    skinningDispatches_.clear();
    if(computeSkinningEnabled_){
        auto& cache=staticSkinningOutputs_.at(currentFrame_);cache.begin(sceneInstances_.size());
        skinningOutputTicket_={static_cast<std::uint32_t>(currentFrame_),cache.generation()};
    }
    std::uint32_t jointBase = 0, vertexBase = 0, morphWeightBase=0;
    const Matrix4 gizmoMatrix = gizmoActive_
        ? multiply(translation(gizmoTranslation_[0],gizmoTranslation_[1],gizmoTranslation_[2]),
            multiply(multiply(rotationX(gizmoRotation_[0]*kPi/180),rotationY(gizmoRotation_[1]*kPi/180)),
                multiply(rotationZ(gizmoRotation_[2]*kPi/180),scale(gizmoScale_[0],gizmoScale_[1],gizmoScale_[2]))))
        : scale(1,1,1);
    std::unordered_map<std::string_view, const NodeAnimationFrame*> animationByNode;
    if (!animationFrames_.empty()) {
        animationByNode.reserve(animationFrames_.size());
        for (const auto& value : animationFrames_) animationByNode.emplace(value.node, &value);
    }
    for (auto& instance : sceneInstances_) {
        const auto& mesh = instance.meshKey == 0 ? asset_ : additionalResources_[instance.meshKey-1]->asset;
        const NodeAnimationFrame* animationPtr = nullptr;
        if (!animationByNode.empty()) {
            const auto foundAnim = animationByNode.find(instance.nodeId);
            if (foundAnim != animationByNode.end()) animationPtr = foundAnim->second;
        }
        AssetPose writablePose;
        std::shared_ptr<const AssetPose> preparedPose;
        auto morph = renderSettings_->morphWeights;
        if (animationPtr != nullptr) {
            writablePose = samplePresentedAnimationPose(mesh,*animationPtr,&loadedAnimations_.at(instance.meshKey));
            morph = animationPtr->morph;
            if (instance.meshKey == 0) { animationIndex_ = animationPtr->clip; }
        } else if (!mesh.animations.empty()) {
            writablePose = sampleAnimationPose(mesh, instance.meshKey == 0 ? animationIndex_ : 0,
                animationTime_,true,&loadedAnimations_.at(instance.meshKey));
        } else {
            if(mesh.morphRanges.empty()||(morph[0]==0.F&&morph[1]==0.F)){
                preparedPose=loadedBindPoses_.at(instance.meshKey);
                ++bindPoseSharedInstances_;
            }else{
                writablePose=*loadedBindPoses_.at(instance.meshKey);
                ++bindPoseCachedCopies_;
            }
        }
        if(!preparedPose){
            if(animationPtr!=nullptr&&animationPtr->expression)
                writablePose=applyExpressionPose(mesh,writablePose,*animationPtr->expression,animationPtr->expressionWeight);
            if(!mesh.morphRanges.empty()){
                for(auto& values:writablePose.morphWeights)for(unsigned index=0;index<std::min<std::size_t>(2,values.size());++index)
                    if(morph[index]!=0)values[index]=morph[index];
                if(animationPtr!=nullptr)applyMorphOverrides(mesh,writablePose,animationPtr->morphOverrides);
            }
            preparedPose=std::make_shared<const AssetPose>(std::move(writablePose));
        }
        const auto& pose=*preparedPose;
        const std::size_t morphWeightCount = morphGpuMeshes_.at(instance.meshKey).weightCount;
        if (morphWeightCount > 0) {
            const auto weights = flattenMorphGpuWeights(mesh, pose);
            if (!weights.empty())
                std::memcpy(static_cast<float*>(morphWeightBuffers_[currentFrame_].mapped) + morphWeightBase,
                    weights.data(), weights.size() * sizeof(float));
        }
        std::memcpy(static_cast<std::array<float,16>*>(jointBuffers_[currentFrame_].mapped) + jointBase,
            pose.jointMatrices.data(), pose.jointMatrices.size()*sizeof(std::array<float,16>));
        const auto& meshInfo = cachedMeshFrameInfo_.at(instance.meshKey);
        const bool staticBindPose = preparedPose == loadedBindPoses_.at(instance.meshKey)
            && morph == cachedStaticMorphWeights_;
        if (!staticBindPose || gizmoActive_) {
            auto bounds = staticBindPose
                ? meshInfo.staticBounds
                : expandBounds(jointBounds_.at(instance.meshKey).evaluate(mesh, morph, pose.jointMatrices, &pose),
                    meshInfo.displacementMargin);
            if (gizmoActive_) {
                bounds = includeTransformedBounds(bounds, gizmoMatrix);
            }
            instance.worldBounds = scene::transformBounds(bounds, instance.model);
        }
        if (recordPose) {
            poseTrace.record(instance.nodeId, mesh, pose, instance.model, instance.worldBounds.minimum,
                instance.worldBounds.maximum, morph, animationPtr);
        }
        instancePoses_.push_back({std::move(preparedPose), instance.meshKey, jointBase, vertexBase, morph,morphWeightBase});
        // Preserve stable pose slices for every instance. Only views that
        // consume deformed geometry require writing the GPU vertex slice.
        const auto& worldBounds = instance.worldBounds;
        const bool requiredByMain = scene::boundsInsideFrustum(viewFrustum_,
            worldBounds.minimum, worldBounds.maximum);
        std::uint8_t cascadeMask = 0;
        for (std::size_t c = 0; c < shadowCascadeFrusta_.size(); ++c) {
            if (scene::boundsInsideFrustum(shadowCascadeFrusta_[c], worldBounds.minimum, worldBounds.maximum))
                cascadeMask |= static_cast<std::uint8_t>(1U << c);
        }
        instanceShadowCascadeMasks_[instance.sourceIndex] = cascadeMask;
        const bool requiredByShadow = cascadeMask != 0;
        const bool consumed = !cullingEnabled_ || requiredByMain || requiredByShadow ||
            std::any_of(objectShadowPages_.begin(), objectShadowPages_.end(), [&](const ObjectShadowPage& page) {
                return local_shadows::spot(page)
                    ? local_shadows::overlaps(page,worldBounds.minimum,worldBounds.maximum)
                    : page.instanceIndex == instance.sourceIndex;
            });
        const bool reusable=!mesh.hasSkin&&mesh.animations.empty()&&mesh.morphRanges.empty()
            &&animationPtr==nullptr&&morph[0]==0.F&&morph[1]==0.F
            &&!std::signbit(morph[0])&&!std::signbit(morph[1]);
        const bool produce=computeSkinningEnabled_
            ?staticSkinningOutputs_.at(currentFrame_).prepareRange(instance.sourceIndex,
                {instance.meshKey,vertexBase,static_cast<std::uint32_t>(mesh.vertices.size())},reusable,consumed)
            :consumed;
        if (produce) {
            const SkinningBatch slice{static_cast<std::uint32_t>(mesh.vertices.size()),jointBase,morph,
                vertexBase,static_cast<std::uint32_t>(instancePoses_.back().pose->jointMatrices.size()),1,
                morphGpuMeshes_.at(instance.meshKey).tableBase,morphWeightBase,morphGpuMeshes_.at(instance.meshKey).weightCount};
            if (skinningDispatches_.empty() || skinningDispatches_.back().meshKey!=instance.meshKey
                || !appendSkinningSlice(skinningDispatches_.back().parameters,slice))
                skinningDispatches_.push_back({instance.meshKey,slice});
        }
        jointBase += static_cast<std::uint32_t>(instancePoses_.back().pose->jointMatrices.size());
        vertexBase += static_cast<std::uint32_t>(mesh.vertices.size());
        morphWeightBase += static_cast<std::uint32_t>(morphWeightCount);
    }
    if (jointBase > 0)
        allocator_->flush(jointBuffers_[currentFrame_], 0,
            std::min<VkDeviceSize>(jointBuffers_[currentFrame_].size, VkDeviceSize(jointBase) * sizeof(std::array<float,16>)));
    if (morphWeightBase > 0)
        allocator_->flush(morphWeightBuffers_[currentFrame_], 0,
            std::min<VkDeviceSize>(morphWeightBuffers_[currentFrame_].size, VkDeviceSize(morphWeightBase) * sizeof(float)));
    if (recordPose) poseTrace.finish();
}
std::array<float,4> CharacterSceneRenderer::instanceFaceLight(
    const LoadedAsset& mesh, const AssetPose& pose, const Matrix4& model) const {
    const AssetFaceSdfProfile* profile = nullptr;
    if(!faceSdfPrepared_)return {0,0,-1,0};
    for (const auto& material : mesh.materials) if (material.faceSdf.present) { profile = &material.faceSdf; break; }
    if (!profile || profile->headNode >= pose.nodeWorldMatrices.size()) return {0,0,-1,0};
    const auto head = multiply(model, pose.nodeWorldMatrices[profile->headNode]);
    const auto& bind = mesh.nodeWorldMatrices.at(profile->headNode);
    const Vector3 local{dot(frameCharacterLight_,normalize({head[0],head[1],head[2]})),
        dot(frameCharacterLight_,normalize({head[4],head[5],head[6]})), dot(frameCharacterLight_,normalize({head[8],head[9],head[10]}))};
    const auto x = normalize({bind[0],bind[1],bind[2]});
    const auto y = normalize({bind[4],bind[5],bind[6]});
    const auto z = normalize({bind[8],bind[9],bind[10]});
    const auto light = normalize({x[0]*local[0]+y[0]*local[1]+z[0]*local[2],
        x[1]*local[0]+y[1]*local[1]+z[1]*local[2], x[2]*local[0]+y[2]*local[1]+z[2]*local[2]});
    return {light[0],light[1],light[2],1};
}

Matrix4 CharacterSceneRenderer::instanceFaceFrame(const LoadedAsset& mesh,const AssetPose& pose,const Matrix4& model) const {
    Matrix4 result=scale(1,1,1);
    if(const auto frame=resolveMaterialFrame(mesh)) {
        const auto& profile=*frame;
        const auto head=multiply(model,pose.nodeWorldMatrices.at(profile.node));
        Matrix4 basis=scale(1,1,1);
        for(unsigned a=0;a<3;++a)for(unsigned c=0;c<3;++c)basis[a*4+c]=profile.basis[a*3+c];
        result=multiply(head,basis);
        for(unsigned a=0;a<3;++a) {
            const auto axis=normalize({result[a*4],result[a*4+1],result[a*4+2]});
            for(unsigned c=0;c<3;++c)result[a*4+c]=axis[c];
        }
        return result;
    }
    return result;
}

void CharacterSceneRenderer::ensureCachedMeshFrameInfo(const std::array<float, 2>& morphWeights) {
    const std::size_t count = additionalResources_.size() + 1;
    if (cachedMeshFrameInfo_.size() == count && cachedStaticMorphWeights_ == morphWeights) return;
    cachedMeshFrameInfo_.resize(count);
    cachedStaticMorphWeights_ = morphWeights;
    for (std::size_t meshKey = 0; meshKey < count; ++meshKey) {
        const auto& mesh = meshKey == 0 ? asset_ : additionalResources_[meshKey - 1]->asset;
        auto& info = cachedMeshFrameInfo_[meshKey];
        info.displacementMargin = materialDisplacementMargin(mesh);
        const auto* bindPose = meshKey < loadedBindPoses_.size() ? loadedBindPoses_[meshKey].get() : nullptr;
        const auto& joints = bindPose ? bindPose->jointMatrices : mesh.jointMatrices;
        info.staticBounds = expandBounds(
            jointBounds_.at(meshKey).evaluate(mesh, morphWeights, joints, bindPose),
            info.displacementMargin);
        info.hasFaceSdf = std::any_of(mesh.materials.begin(), mesh.materials.end(),
            [](const AssetMaterial& m) { return m.faceSdf.present; });
        info.hasFaceFrame = resolveMaterialFrame(mesh).has_value();
    }
}

void CharacterSceneRenderer::rebuildSceneInstances() {
    ensureCachedMeshFrameInfo(renderSettings_->morphWeights);
    std::vector<scene::AxisAlignedBounds> meshBounds;
    meshBounds.reserve(cachedMeshFrameInfo_.size());
    for (const auto& info : cachedMeshFrameInfo_) meshBounds.push_back(info.staticBounds);
    if (gizmoActive_) {
        constexpr float kPi = 3.14159265358979323846F;
        const Matrix4 gizmo = multiply(translation(gizmoTranslation_[0], gizmoTranslation_[1], gizmoTranslation_[2]),
            multiply(multiply(rotationX(gizmoRotation_[0] * kPi / 180.0F), rotationY(gizmoRotation_[1] * kPi / 180.0F)),
                multiply(rotationZ(gizmoRotation_[2] * kPi / 180.0F), scale(gizmoScale_[0], gizmoScale_[1], gizmoScale_[2]))));
        for (std::size_t meshKey = 0; meshKey < meshBounds.size(); ++meshKey) {
            meshBounds[meshKey] = includeTransformedBounds(meshBounds[meshKey], gizmo);
            meshBounds[meshKey] = expandBounds(meshBounds[meshKey], cachedMeshFrameInfo_[meshKey].displacementMargin);
        }
    }
    // Instances come from scene nodes; the QA stress knob clones a
    // single-node scene onto a grid to prove draw counts stay flat as
    // instances grow.
    sceneInstances_.clear();
    if (scene_.nodes.size() == 1 && scene_.nodes.front().visible && qaInstanceCount_ > 1) {
        sceneInstances_.reserve(qaInstanceCount_);
        const std::uint32_t gridSide = static_cast<std::uint32_t>(
            std::ceil(std::sqrt(static_cast<double>(qaInstanceCount_))));
        constexpr float kGridSpacing = 2.2F;
        for (std::uint32_t index = 0; index < qaInstanceCount_; ++index) {
            const float offsetX =
                static_cast<float>(index % gridSide) * kGridSpacing;
            const float offsetZ =
                static_cast<float>(index / gridSide) * kGridSpacing;
            scene::SceneInstance instance{};
            instance.model = multiply(
                translation(offsetX, 0.0F, offsetZ), currentModel_);
            instance.worldBounds = scene::transformBounds(
                meshBounds.front(), instance.model);
            instance.sourceIndex = index;
            instance.nodeId = scene_.nodes.front().id;
            instance.meshKey = 0;
            sceneInstances_.push_back(instance);
        }
    } else {
        const auto& nodeWorldTransforms = sceneTransforms_.resolve(scene_);
        bool visMatches = cachedNodeLayoutValid_ && cachedNodeVisibility_.size() == scene_.nodes.size()
            && cachedNodeMeshKeys_.size() == scene_.nodes.size();
        for (std::size_t i = 0; visMatches && i < scene_.nodes.size(); ++i)
            visMatches = cachedNodeVisibility_[i] == static_cast<std::uint8_t>(scene_.nodes[i].visible ? 1 : 0);
        if (!visMatches) {
            cachedNodeMeshKeys_.clear();
            cachedNodeMeshKeys_.reserve(scene_.nodes.size());
            cachedNodeVisibility_.resize(scene_.nodes.size());
            for (std::size_t i = 0; i < scene_.nodes.size(); ++i) {
                const auto& node = scene_.nodes[i];
                cachedNodeVisibility_[i] = node.visible ? 1 : 0;
                const auto found = node.visible ? loadedResourceMeshKeys_.find(node.resourceId) : loadedResourceMeshKeys_.end();
                cachedNodeMeshKeys_.push_back(found == loadedResourceMeshKeys_.end() ? meshBounds.size() : found->second);
            }
            cachedNodeOrder_ = scene::stableMeshNodeOrder(cachedNodeMeshKeys_, meshBounds.size());
            cachedNodeLayoutValid_ = true;
        }
        const auto& nodeMeshKeys = cachedNodeMeshKeys_;
        const auto& nodeOrder = cachedNodeOrder_;
        sceneInstances_.reserve(nodeOrder.size());
        for (const auto nodeIndex : nodeOrder) {
            const auto meshKey = nodeMeshKeys[nodeIndex];
            const scene::SceneNodeDesc& node = scene_.nodes[nodeIndex];
            const scene::AxisAlignedBounds& localBounds = meshBounds.at(meshKey);
            const Matrix4 nodeTransform = nodeIndex
                < nodeWorldTransforms.size()
                ? nodeWorldTransforms[nodeIndex]
                : scene::composeTrs(
                    node.translation, node.rotation, node.scale);
            scene::SceneInstance instance{};
            instance.model = meshKey == 0
                ? multiply(nodeTransform, currentModel_)
                : nodeTransform;
            instance.worldBounds =
                scene::transformBounds(localBounds, instance.model);
            instance.sourceIndex =
                static_cast<std::uint32_t>(sceneInstances_.size());
            instance.meshKey = static_cast<std::uint32_t>(meshKey);
            instance.nodeId = node.id;
            sceneInstances_.push_back(instance);
        }
    }

    if(referenceCamera_&&!sceneInstances_.empty()){
        std::array<float,3> lo=sceneInstances_.front().worldBounds.minimum,hi=sceneInstances_.front().worldBounds.maximum;
        for(const auto& instance:sceneInstances_)for(unsigned a=0;a<3;++a){lo[a]=std::min(lo[a],instance.worldBounds.minimum[a]);hi[a]=std::max(hi[a],instance.worldBounds.maximum[a]);}
        ReferenceCameraView device;device.extent=referenceCamera_->descriptor().extent;device.depthConvention=ReferenceDepthConvention::Forward;
        const auto matrix=multiply(projectionMatrix_,viewMatrix_);for(unsigned c=0;c<4;++c)for(unsigned r=0;r<4;++r)device.projection.parameters.columns[c][r]=matrix[c*4+r];
        viewFrustum_=prepareReferenceRasterFrustum(*referenceCamera_,PreparedReferenceCameraView(device),lo,hi,false).planes();
        if(referenceProjectedSurface_||renderSettings_->outline.silhouetteWidthPixels>0){viewFrustum_={};viewFrustum_.conservativeMargin=0;viewFrustum_.referenceWPlane={0,0,0,0};}
    }
    materialOriginInstances_=materialOriginNodes_.empty()?nullptr:
        std::make_shared<const MaterialOriginInstances>(sceneInstances_,materialOriginNodes_);
    if(materialOriginInstances_&&materialOriginInstances_->gpuCount()>instanceCapacity_)
        throw std::length_error("Material origin instances exceed the allocated frame buffer");
    prepareObjectShadows();
    prepareInstancePoses();
    if (gpuCullingEnabled_ && (!singlePassOpaqueActive_ || visibilityPrototype_) && !sceneInstances_.empty()) {
        std::vector<GpuCullBounds> bounds;
        std::vector<VkDrawIndexedIndirectCommand> commands;
        std::vector<GpuSurfaceIdentity> surfaces;
        indirectInstanceOffsets_.clear();
        for (const auto& instance : sceneInstances_) {
            indirectInstanceOffsets_.push_back(commands.size());
            bounds.push_back({
                {instance.worldBounds.minimum[0], instance.worldBounds.minimum[1], instance.worldBounds.minimum[2], 0},
                {instance.worldBounds.maximum[0], instance.worldBounds.maximum[1], instance.worldBounds.maximum[2], 0}});
            const auto& mesh = instance.meshKey == 0 ? asset_ : additionalResources_[instance.meshKey - 1]->asset;
            std::uint32_t primitiveIndex=0;
            const auto materialBase=instance.meshKey==0?0U:
                static_cast<std::uint32_t>(additionalResources_[instance.meshKey-1]->globalMaterialBase);
            for (const auto& primitive : mesh.primitives) {
                commands.push_back({primitive.indexCount, 1, primitive.firstIndex, 0, instance.sourceIndex});
                if(visibilityPrototype_)surfaces.push_back({instance.sourceIndex,primitiveIndex,materialBase+primitive.materialIndex,0});
                ++primitiveIndex;
            }
        }
        const auto capacity = std::max(bounds.size(), commands.size());
        if (gpuCullingCapacities_[currentFrame_] < capacity) {
            auto resources = std::make_unique<GpuCullingResources>(*rhi_);
            resources->initialize(azurerender::readBinaryFile(shaderDirectory_ +
                                  (visibilityPrototype_?"/visibility_prototype.comp.spv":"/cull_indirect.comp.spv")),
                                  static_cast<std::uint32_t>(capacity),visibilityPrototype_,referenceCameraPrepared_);
            gpuCullingFrames_[currentFrame_] = std::move(resources);
            gpuCullingCapacities_[currentFrame_] = capacity;
        }
        if(visibilityPrototype_) {
            VisibilityPrototype::validateSources(bounds,commands,surfaces);
            gpuCullingFrames_[currentFrame_]->upload(bounds,commands,surfaces);
        } else gpuCullingFrames_[currentFrame_]->upload(bounds, commands);
    }
    visibleInstances_.clear();
    if (cullingEnabled_) {
        static_cast<void>(scene::appendVisibleInstances(
            sceneInstances_, viewFrustum_, visibleInstances_));
    } else {
        for (const scene::SceneInstance& entry : sceneInstances_) {
            visibleInstances_.push_back(&entry);
        }
    }

    visibleSpansByMeshKey_.clear();
    for (std::size_t slot = 0; slot < visibleInstances_.size(); ++slot) {
        const std::uint32_t meshKey = visibleInstances_[slot]->meshKey;
        const std::uint32_t sourceIndex =
            visibleInstances_[slot]->sourceIndex;
        if (!visibleSpansByMeshKey_.empty()
            && visibleSpansByMeshKey_.back()[0] == meshKey
            && scene::mirroredTransform(sceneInstances_[visibleSpansByMeshKey_.back()[1]].model)
                == scene::mirroredTransform(visibleInstances_[slot]->model)
            && visibleSpansByMeshKey_.back()[1]
                    + visibleSpansByMeshKey_.back()[2]
                == sourceIndex) {
            ++visibleSpansByMeshKey_.back()[2];
        } else {
            visibleSpansByMeshKey_.push_back(
                {meshKey, sourceIndex, 1U});
        }
    }
    visibleShadowSpansByMeshKey_.clear();
    for (std::size_t slot = 0; slot < sceneInstances_.size(); ++slot) {
        const scene::SceneInstance* instance = &sceneInstances_[slot];
        if (cullingEnabled_ && instanceShadowCascadeMasks_[slot] == 0) {
            continue;
        }
        const std::uint32_t meshKey = instance->meshKey;
        if (!visibleShadowSpansByMeshKey_.empty()
            && visibleShadowSpansByMeshKey_.back()[0] == meshKey
            && visibleShadowSpansByMeshKey_.back()[1]
                    + visibleShadowSpansByMeshKey_.back()[2]
                == instance->sourceIndex) {
            ++visibleShadowSpansByMeshKey_.back()[2];
        } else {
            visibleShadowSpansByMeshKey_.push_back(
                {meshKey, instance->sourceIndex, 1U});
        }
    }

    if (sceneInstances_.empty() || instanceBuffers_.empty()) {
        return;
    }
    auto* destination = static_cast<InstanceGpuData*>(
        instanceBuffers_[currentFrame_].mapped);
    const std::size_t instanceCount = sceneInstances_.size();
    const Matrix4 kIdentityFaceFrame = scale(1.0F, 1.0F, 1.0F);
    for (std::size_t slot = 0; slot < instanceCount; ++slot) {
        const Matrix4& model = sceneInstances_[slot].model;
        destination[slot].model = model;
        const std::uint32_t meshKey = sceneInstances_[slot].meshKey;
        const auto& pose = instancePoses_.at(slot);
        const auto& mesh = meshKey == 0 ? asset_ : additionalResources_[meshKey-1]->asset;
        const auto& meshInfo = cachedMeshFrameInfo_.at(meshKey);
        destination[slot].meta = {pose.jointBase, pose.vertexBase, morphGpuMeshes_.at(meshKey).tableBase, pose.morphWeightBase};
        destination[slot].faceLight = (faceSdfPrepared_ && meshInfo.hasFaceSdf)
            ? instanceFaceLight(mesh, *pose.pose, model)
            : std::array<float, 4>{0.0F, 0.0F, -1.0F, 0.0F};
        destination[slot].morph = {pose.morph[0], pose.morph[1]};
        destination[slot].objectShadowIndex=0;
        destination[slot].instanceFlags=0;
        destination[slot].faceFrame = meshInfo.hasFaceFrame
            ? instanceFaceFrame(mesh, *pose.pose, model)
            : kIdentityFaceFrame;
        // The same association as the per-frame uniform path so a single
        // instance reproduces the original values exactly.
        const auto clip=multiply(samplingProjectionMatrix_, multiply(viewMatrix_, model));
        destination[slot].modelViewProjection=clip;
        if(conservativeClipMatrices_.size()<sceneInstances_.size())conservativeClipMatrices_.resize(sceneInstances_.size());
        conservativeClipMatrices_[slot]=clip;
        for (std::size_t cascade = 0;
             cascade < kShadowCascadeCount;
             ++cascade) {
            destination[slot].cascadeLightModelViewProjection[cascade] =
                multiply(cascadeLightViewProjections_[cascade], model);
        }
    }
    for(std::size_t index=0;index<objectShadowPages_.size();++index)
        if(!local_shadows::spot(objectShadowPages_[index]))
            destination[objectShadowPages_[index].instanceIndex].objectShadowIndex=static_cast<std::uint32_t>(index+1);
    if(materialOriginInstances_)for(const auto& copy:materialOriginInstances_->copies()) {
        const auto& instance=sceneInstances_.at(copy.sourceIndex);
        const auto& pose=instancePoses_.at(copy.sourceIndex).pose;
        const auto origin=multiply(instance.model,pose->nodeWorldMatrices.at(copy.node));
        auto& alias=destination[copy.gpuIndex];alias=destination[copy.sourceIndex];
        for(unsigned axis=0;axis<3;++axis)alias.faceFrame[12+axis]=origin[12+axis];
        alias.instanceFlags|=InstanceGpuData::kMaterialRimOrigin;
    }
    allocator_->flush(instanceBuffers_[currentFrame_],0,instanceBuffers_[currentFrame_].size);
}

std::uint32_t CharacterSceneRenderer::materialOriginFirstInstance(const AssetMaterial& material,
    const SceneInstanceSnapshot* snapshot,std::uint32_t first,std::uint32_t count) const {
    const auto& origin=material.nprDiffuse.rimOrigin;
    if(!origin.present)return first;
    const auto& plan=snapshot?snapshot->materialOrigins:materialOriginInstances_;
    if(!plan)throw std::logic_error("Material rim origin instance plan is unavailable");
    return plan->firstInstance(origin.node,first,count);
}

void CharacterSceneRenderer::prepareObjectShadows(){
    std::unordered_map<std::string,const ecs::ObjectShadowComponent*> settings;
    for(const auto& node:scene_.nodes)if(node.objectShadow&&node.objectShadow->enabled)settings.emplace(node.id,&*node.objectShadow);
    std::vector<ObjectShadowInput> inputs;
    for(const auto& instance:sceneInstances_){
        const auto found=settings.find(instance.nodeId);
        if(found!=settings.end())inputs.push_back({*found->second,instance.model,instance.sourceIndex});
    }
    if(!inputs.empty()&&!objectShadowPrepared_)throw std::runtime_error("Object shadow layout is unavailable; reload the scene with a supported resource profile");
    objectShadowPages_=buildObjectShadowFrame(inputs,internal::scaleVector(frameCharacterLight_,-1.F)).pages;
    // An enabled shadow component on a light-only node opts this spot into the
    // same frame-owned atlas. Resolve after clustering, including light budget cuts.
    if(!settings.empty()&&!sceneInstances_.empty()) {
        std::unordered_map<std::uint64_t,const ecs::ObjectShadowComponent*> spots;
        for(const auto& source:scene_.lights) {
            if(!source.enabled||source.shape.type!=LightKind::Spot||!settings.count(source.nodeId))continue;
            const auto node=std::find_if(scene_.nodes.begin(),scene_.nodes.end(),
                [&](const auto& item){return item.id==source.nodeId;});
            if(node!=scene_.nodes.end()&&node->resourceId.empty())
                spots.emplace(stableSceneLightId(source.id),settings.at(source.nodeId));
        }
        if(!spots.empty()) {
            if(!objectShadowPrepared_||referenceObjectVisibilityActive())
                throw std::runtime_error("Spotlight shadows require an available scene object atlas");
            const auto& lights=frameLights_.lights();
            for(std::size_t i=0;i<lights.size();++i) {
                const auto found=spots.find(lights[i].stableId);
                if(found==spots.end())continue;
                auto& gpu=packedLights_.at(i);
                local_shadows::append(objectShadowPages_,lights[i],*found->second,gpu);
                std::memcpy(static_cast<char*>(lightBuffers_[currentFrame_].mapped)+i*sizeof(gpu),&gpu,sizeof(gpu));
            }
        }
    }
    if(!objectShadowPrepared_)return;
    const std::size_t count=bindlessTextures_?1:totalMaterialCount();
    const bool materialVisibility=referenceObjectVisibilityActive();
    if(referenceMaterialVisibilityBound_[currentFrame_]!=materialVisibility){
        for(std::size_t index=0;index<count;++index)
            writeReferenceMaterialVisibilityDescriptors(descriptorSets_.at(currentFrame_*count+index),
                static_cast<unsigned>(currentFrame_),materialVisibility);
        referenceMaterialVisibilityBound_[currentFrame_]=materialVisibility;
    }
    if(referenceObjectVisibilityActive()&&!objectShadowPages_.empty()){
        SceneReferenceObjectShadowRasterArray raster{};
        bool active=false;
        for(auto& page:objectShadowPages_){
            if(const auto parameters=sceneReferenceObjectShadowRaster(*referenceCamera_,page)){
                raster[page.page]=*parameters;
                page.referenceRaster=true;
                active=true;
            }
        }
        if(active){
            auto& uniform=uniformBuffers_[currentFrame_];
            constexpr auto offset=sizeof(UniformBufferObject);
            if(uniform.size<offset+sizeof(raster))throw std::logic_error("Reference object raster uniforms were not prepared");
            std::memcpy(static_cast<char*>(uniform.mapped)+offset,raster.data(),sizeof(raster));
            allocator_->flush(uniform,offset,sizeof(raster));
        }
    }
    std::vector<ObjectShadowGpuRecord> records;
    for(const auto& page:objectShadowPages_)records.push_back(page.gpu);
    shadowBounds_[currentFrame_]->writeObjectRecords(records);
    if(!objectShadowPages_.empty())objectShadowAtlas_->ensureImage(objectShadowMaxDimension_);
    const auto view=objectShadowAtlas_->view()?objectShadowAtlas_->view():shadowImageView_;
    if(objectShadowBoundViews_[currentFrame_]==view)return;
    for(std::size_t index=0;index<count;++index)
        rhi_->writeDescriptorImage({descriptorSets_.at(currentFrame_*count+index),29,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            view,VK_NULL_HANDLE,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
    objectShadowBoundViews_[currentFrame_]=view;
}

const rhi::GpuBuffer& CharacterSceneRenderer::renderVertexBuffer(
    const std::uint32_t meshKey,
    const std::uint32_t frameIndex) const {
    (void)frameIndex;
    return meshKey == 0 ? vertexBuffer_ : additionalResources_[meshKey - 1]->vertexBuffer;
}

const rhi::GpuBuffer& CharacterSceneRenderer::renderIndexBuffer(
    const std::uint32_t meshKey) const {
    return meshKey == 0
        ? indexBuffer_
        : additionalResources_[meshKey - 1]->indexBuffer;
}

namespace {
struct CharacterSceneBuffers {
    CharacterResource lights, clusterHeaders, clusterIndices;
    std::optional<CharacterResource> transparentIndices;
    std::optional<CharacterResource> irradiance;
};
constexpr RenderGraphKey<CharacterSceneBuffers> sceneBuffers{"character.scene-buffers"};

CharacterResource importHostStorage(RenderGraph& graph, const std::string& name, const rhi::GpuBuffer& buffer) {
    rhi::BufferBarrierDesc initial{};
    initial.buffer = buffer.buffer;
    initial.size = buffer.size;
    initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
    initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    return graph.importBuffer(name, initial);
}
}

void CharacterSceneRenderer::registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                                           const RenderContext& context) {
    RenderGraphBlackboard board;
    for (auto stage : {RenderFeatureStage::ComputePrepass, RenderFeatureStage::Shadow, RenderFeatureStage::OpaqueScene})
        registerStagePasses(stage, graph, resources, context, board);
}

void CharacterSceneRenderer::registerStagePasses(RenderFeatureStage stage,RenderGraph& graph,
    const SceneGraphResources& resources,const RenderContext& context,RenderGraphBlackboard& board) {
    switch(stage) {
        case RenderFeatureStage::ComputePrepass: declareGeometryInputs(graph,resources,context,board); break;
        case RenderFeatureStage::Shadow: shadowFeature_.declarePasses(graph,resources,context,board); break;
        case RenderFeatureStage::OpaqueScene: declareOpaquePasses(graph,resources,context,board); break;
        default: break;
    }
}

void CharacterSceneRenderer::declareGeometryInputs(RenderGraph& graph, const SceneGraphResources& resources,
                                                   const RenderContext& context, RenderGraphBlackboard& board) {
    auto commandContext = context;
    commandContext.scene = {};
    const auto frozenContext = std::make_shared<const RenderContext>(std::move(commandContext));
    std::vector<RenderGraph::ResourceId> vertexInputs(meshResourceCount_);
    std::vector<RenderGraph::ResourceId> indexInputs(meshResourceCount_);
    const auto sourceVertexBuffer = [this](const std::uint32_t meshKey)
        -> const rhi::GpuBuffer& {
        return meshKey == 0
            ? vertexBuffer_
            : additionalResources_[meshKey - 1]->vertexBuffer;
    };
    const auto meshIndexBuffer = [this](const std::uint32_t meshKey)
        -> const rhi::GpuBuffer& {
        return meshKey == 0
            ? indexBuffer_
            : additionalResources_[meshKey - 1]->indexBuffer;
    };

    rhi::BufferBarrierDesc jointInitial{};
    jointInitial.buffer = jointBuffers_[context.currentFrame].buffer;
    jointInitial.size = jointBuffers_[context.currentFrame].size;
    jointInitial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
    jointInitial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    const auto jointResource = graph.importBuffer(
        "character-joints", jointInitial);
    const auto lightResource = importHostStorage(graph,
        "character-lights", lightBuffers_[context.currentFrame]);
    const auto morphTargetResource=importHostStorage(graph,"character-morph-targets-v1",morphTargetBuffer_);
    const auto morphWeightResource=importHostStorage(graph,"character-morph-weights",morphWeightBuffers_[context.currentFrame]);
    const auto instanceResource=importHostStorage(graph,"character-instances-v2",instanceBuffers_[context.currentFrame]);
    if (viewFog_) viewFog_->declarePasses(graph,resources,context,board);
    else board.publish(characterFog,CharacterFogOutputs{});
    const auto clusterHeaderResource = importHostStorage(graph,
        "character-cluster-headers",
        clusterHeaderBuffers_[context.currentFrame]);
    const auto clusterIndexResource = importHostStorage(graph,
        "character-cluster-indices",
        clusterIndexBuffers_[context.currentFrame]);

    std::optional<RenderGraph::ResourceId> gpuTransparentResource;
    if(const auto ticket=gpuTransparentTickets_[context.currentFrame]){
        auto* owner=gpuTransparentSort_.get();const auto& buffer=owner->indices(context.currentFrame);
        rhi::BufferBarrierDesc initial{};initial.buffer=buffer.buffer;initial.size=buffer.size;
        initial.dstStageMask=VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;initial.dstAccessMask=VK_ACCESS_INDEX_READ_BIT;
        gpuTransparentResource=graph.importBuffer("transparent-sorted-indices",initial);
        const auto pass=graph.addCommandPass("character-transparent-prepare",[owner,ticket](rhi::ICommandRecorder& commands){owner->record(commands,*ticket);});
        graph.use(pass,jointResource,RenderGraphUsage::Storage,false);
        graph.use(pass,*gpuTransparentResource,RenderGraphUsage::Storage,true);
    }else if(!oitIndexBuffers_.empty()&&oitIndexBuffers_[context.currentFrame].buffer){
        const auto& buffer=oitIndexBuffers_[context.currentFrame];
        rhi::BufferBarrierDesc initial{};
        initial.buffer=buffer.buffer;initial.size=buffer.size;
        initial.dstStageMask=VK_PIPELINE_STAGE_HOST_BIT;initial.dstAccessMask=VK_ACCESS_HOST_WRITE_BIT;
        gpuTransparentResource=graph.importBuffer("transparent-sorted-indices",initial);
    }
    std::optional<RenderGraph::PassId> skinningPass;
    if (computeSkinningEnabled_) {
        skinningPass = graph.addCommandPass("character-skinning",
            [this, frozenContext, dispatches = skinningDispatches_,ticket=skinningOutputTicket_,
             meshCount = meshResourceCount_](rhi::ICommandRecorder& commands) {
                for (std::uint32_t meshKey = 0; meshKey < meshCount; ++meshKey)
                    recordComputeSkinningMesh(*frozenContext, meshKey, &commands, &dispatches);
                noteSkinningOutputRecorded(ticket);
            }, true);
        graph.use(*skinningPass, jointResource, RenderGraphUsage::Storage, false);
        graph.use(*skinningPass,morphTargetResource,RenderGraphUsage::Storage,false);
        graph.use(*skinningPass,morphWeightResource,RenderGraphUsage::Storage,false);
    }

    std::optional<RenderGraph::ResourceId> skinnedResource;
    if (skinningPass) {
        rhi::BufferBarrierDesc initial{};
        initial.buffer = skinnedVertexBuffers_[context.currentFrame].buffer;
        initial.size = skinnedVertexBuffers_[context.currentFrame].size;
        initial.dstStageMask = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        initial.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        skinnedResource = graph.importBuffer("character-instance-skinned", initial);
        graph.use(*skinningPass, *skinnedResource, RenderGraphUsage::Storage, true);
    }

    for (std::uint32_t meshKey = 0; meshKey < meshResourceCount_; ++meshKey) {
        const rhi::GpuBuffer& input = sourceVertexBuffer(meshKey);
        rhi::BufferBarrierDesc vertexInitial{};
        vertexInitial.buffer = input.buffer;
        vertexInitial.size = input.size;
        vertexInitial.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        vertexInitial.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        const auto inputResource = graph.importBuffer(
            "character-vertex-source-" + std::to_string(meshKey),
            vertexInitial);

        vertexInputs[meshKey] = inputResource;

        const rhi::GpuBuffer& indices = meshIndexBuffer(meshKey);
        rhi::BufferBarrierDesc indexInitial{};
        indexInitial.buffer = indices.buffer;
        indexInitial.size = indices.size;
        indexInitial.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        indexInitial.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        indexInputs[meshKey] = graph.importBuffer(
            "character-index-" + std::to_string(meshKey), indexInitial);

        if (skinningPass) {
            graph.use(*skinningPass, inputResource, RenderGraphUsage::Storage, false);
        }
    }

    const auto frozenInstances = instanceSnapshot_;
    if (!frozenInstances) throw std::logic_error("Scene passes require a prepared instance snapshot");
    frozenInstances->validateForRecording();
    if (frozenInstances->buffers.transparentPrimitives.size() != meshResourceCount_)
        throw std::logic_error("Snapshot transparent mesh mapping incomplete");
    for (std::size_t key = 0; key < meshResourceCount_; ++key) {
        const auto& mesh = key == 0 ? asset_ : additionalResources_[key - 1]->asset;
        for (const auto index : frozenInstances->buffers.transparentPrimitives[key])
            if (index >= mesh.primitives.size())
                throw std::out_of_range("Snapshot transparent primitive mapping");
    }
    board.publish(characterGeometry, CharacterGeometryBindings{frozenContext,frozenInstances,std::move(vertexInputs),std::move(indexInputs),
        jointResource,instanceResource,morphTargetResource,morphWeightResource,skinnedResource});
    std::optional<CharacterResource> grid;
    if(!irradianceFrameBuffers_.empty())
        grid=importHostStorage(graph,"character-irradiance-grid",irradianceFrameBuffers_.at(context.currentFrame));
    board.publish(sceneBuffers, CharacterSceneBuffers{lightResource, clusterHeaderResource, clusterIndexResource, gpuTransparentResource,grid});
}

void CharacterSceneRenderer::declareOpaquePasses(RenderGraph& graph,const SceneGraphResources& resources,
                                                 const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry=board.require(characterGeometry);
    const auto& frozenContext=geometry.context;
    const auto& frozenInstances=geometry.instances;
    const auto& vertexResources=geometry.vertices;
    const auto& indexResources=geometry.indices;
    const auto jointResource=geometry.joints,instanceResource=geometry.instanceData;
    const auto morphTargetResource=geometry.morphTargets,morphWeightResource=geometry.morphWeights;
    const auto skinnedResource=geometry.skinned;
    const auto& [lightResource,clusterHeaderResource,clusterIndexResource,gpuTransparentResource,grid]=board.require(sceneBuffers);
    const auto& [fogResource,generatedFog]=board.require(characterFog);
    const auto& [boundsResource,objectRecordsResource,objectAtlasResource]=board.require(characterShadow);
    const auto mainCounters = std::make_shared<SceneSubmissionCounters>();
    mainCounters->instances = frozenInstances->instances.size();
    mainCounters->visibleInstances = frozenInstances->visibleIndices.size();
    const auto transparentChunks = transparentDrawsPrepared_
        ? std::min<std::size_t>(4, std::max<std::size_t>(1, (frozenInstances->visibleIndices.size() + 7) / 8)) : 0;
    const auto stageCounters = std::make_shared<std::vector<SceneSubmissionCounters>>(1 + transparentChunks);
    std::optional<RenderGraph::ResourceId> indirectResource;
    if (gpuCullingFrames_[context.currentFrame] && (!frozenInstances->singlePassOpaqueActive || visibilityPrototype_)) {
        auto* culling = gpuCullingFrames_[context.currentFrame].get();
        const auto importHostBuffer = [&graph](const char* name, const rhi::GpuBuffer& buffer) {
            rhi::BufferBarrierDesc initial{};
            initial.buffer = buffer.buffer;
            initial.size = buffer.size;
            initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
            initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
            return graph.importBuffer(name, initial);
        };
        const auto bounds = importHostBuffer("cull-bounds", culling->bounds());
        const auto source = importHostBuffer("cull-source", culling->source());
        rhi::BufferBarrierDesc outputInitial{};
        outputInitial.buffer = culling->output().buffer;
        outputInitial.size = culling->output().size;
        outputInitial.dstStageMask = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
        outputInitial.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        indirectResource = graph.importBuffer("cull-output", outputInitial);
        GpuCullParameters parameters{viewFrustum_.planes, 0, cullingEnabled_ ? 1U : 0U};
        parameters.conservativeMargin=viewFrustum_.conservativeMargin;parameters.referenceWPlane=viewFrustum_.referenceWPlane;
        const auto cull = graph.addCommandPass("character-gpu-culling",
            [culling, parameters](rhi::ICommandRecorder& commands) { culling->record(commands, parameters); }, true);
        graph.use(cull, bounds, RenderGraphUsage::Storage, false);
        graph.use(cull, source, RenderGraphUsage::Storage, false);
        graph.use(cull, *indirectResource, RenderGraphUsage::Storage, true);
        if(visibilityPrototype_) {
            const auto identities=importHostBuffer("visibility-surface-source",culling->surfaceSource());
            rhi::BufferBarrierDesc initial{};
            initial.buffer=culling->surfaceOutput().buffer;initial.size=culling->surfaceOutput().size;
            initial.dstStageMask=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            initial.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
            const auto output=graph.importBuffer("visibility-surface-output",initial);
            graph.use(cull,identities,RenderGraphUsage::Storage,false);
            graph.use(cull,output,RenderGraphUsage::Storage,true);
        }
    }
    std::optional<RenderGraph::ResourceId> referenceMaterialIds;
    std::optional<RenderGraph::PassId> referenceVisibilityPass;
    if(referenceDepthActive()){
        const auto slot=context.currentFrame;
        const bool objectVisibility=referenceObjectVisibilityActive();
        const auto pass=graph.addGraphicsPass("character-reference-depth",referenceSceneDepth_->begin(slot),
            [this,frozenContext,frozenInstances](rhi::ICommandRecorder& commands){
                recordDepthCoverage(*frozenContext,*frozenInstances,commands,DepthCoverageMode::ReferenceDepth);
            });
        rhi::ImageBarrierDesc raster{};raster.image=referenceSceneDepth_->rasterImage(slot);
        rhi::ImageBarrierDesc hardware{};hardware.image=referenceSceneDepth_->hardwareImage(slot);
        hardware.aspectMask=referenceSceneDepth_->hardwareAspects();
        const auto rasterResource=graph.importImage("character-reference-r32",raster);
        graph.attachment(pass,rasterResource,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(pass,graph.importImage("character-reference-d32",hardware),RenderGraphUsage::DepthAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        if(referenceSceneDepth_->visibilityInputs()){
            rhi::ImageBarrierDesc normal{};normal.image=referenceSceneDepth_->packedNormalImage(slot);
            rhi::ImageBarrierDesc identity{};identity.image=referenceSceneDepth_->objectIdImage(slot);
            const auto normalResource=graph.importImage("character-reference-normal",normal);
            const auto identityResource=graph.importImage("character-reference-object-id",identity);
            graph.attachment(pass,normalResource,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            graph.attachment(pass,identityResource,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if(objectVisibility){
                referenceMaterialIds=identityResource;
                const auto output=graph.addCommandPass("character-reference-object-visibility",
                    [this,slot,frozenInstances](rhi::ICommandRecorder& commands){recordReferenceObjectVisibility(commands,slot,*frozenInstances);});
                referenceVisibilityPass=output;
                if(objectAtlasResource){
                    for(const auto input:{rasterResource,normalResource,identityResource,*objectAtlasResource})
                        graph.use(output,input,RenderGraphUsage::Sampled,false);
                }else graph.dependsOn(output,pass);
            }
        }
        for(const auto input:{jointResource,morphTargetResource,morphWeightResource,instanceResource})
            graph.use(pass,input,RenderGraphUsage::VertexStorage,false);
        if(skinnedResource)graph.use(pass,*skinnedResource,RenderGraphUsage::VertexStorage,false);
        for(std::uint32_t key=0;key<meshResourceCount_;++key){
            graph.use(pass,vertexResources[key],RenderGraphUsage::VertexBuffer,false);
            graph.use(pass,indexResources[key],RenderGraphUsage::IndexBuffer,false);
        }
        pendingReferenceDepth_=ReferenceDepthSubmission{slot,referenceVisibilityActive(),objectVisibility,0};
    }
    const auto useReferenceVisibility=[&](RenderGraph::PassId pass){
        if(!referenceVisibilityPass||!objectShadowPrepared_)return;
        // The visibility owner transitions its RG8 output within the command pass.
        graph.dependsOn(pass,*referenceVisibilityPass);
        graph.use(pass,*referenceMaterialIds,RenderGraphUsage::Sampled,false);
    };
    rhi::ImageBarrierDesc overlayInitial{};overlayInitial.image=overlaySceneDepth_[context.currentFrame].image.image;
    overlayInitial.newLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    const auto overlayDepth=graph.importImage("character-overlay-depth",overlayInitial);
    rhi::RenderPassBeginDesc overlayBegin{};overlayBegin.renderPass=snapshotPass();
    overlayBegin.framebuffer=snapshotFramebuffer(context.currentFrame);overlayBegin.extent=context.renderExtent;
    VkClearValue linearClear{};linearClear.color.float32[0]=100000;VkClearValue depthClear{};depthClear.depthStencil={1,0};
    VkClearValue colorClear{};overlayBegin.clearValues=snapshotMultisampling_?std::vector<VkClearValue>{colorClear,depthClear,linearClear}:std::vector<VkClearValue>{colorClear,linearClear,depthClear};
    std::array<RenderGraph::ResourceId,3> snapshotSources{};
    if(snapshotMultisampling_)snapshotSources=snapshotMultisampling_->importSources(graph,context.currentFrame,"character-opaque-source");
    if(surfaceRadiance_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)overlayBegin.clearValues.push_back(SurfaceRadianceCache::clearValue(kind));
    else if(singlePassOpaquePrepared_)for(unsigned kind=0;kind<3;++kind)overlayBegin.clearValues.push_back(VkClearValue{});
    rhi::ImageBarrierDesc snapshotState{};snapshotState.image=opaqueSceneColor_[context.currentFrame].image.image;
    const auto snapshotColor=graph.importImage(kCameraOpaqueColorResource,snapshotState);
    rhi::ImageBarrierDesc depthState{};depthState.image=overlayDepthAttachments_[context.currentFrame].image;depthState.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;
    const auto snapshotDepth=graph.importImage("character-opaque-hardware-depth",depthState);
    std::array<std::optional<RenderGraph::ResourceId>,3> singlePassResources{};
    if(singlePassOpaquePrepared_){
        rhi::ImageBarrierDesc normalState{};normalState.image=singlePassNormal_[context.currentFrame].image.image;
        singlePassResources[0]=graph.importImage("character-single-pass-normal",normalState);
        rhi::ImageBarrierDesc responseState{};responseState.image=singlePassSsrResponse_[context.currentFrame].image.image;
        singlePassResources[1]=graph.importImage("character-single-pass-ssr-response",responseState);
        rhi::ImageBarrierDesc ambientState{};ambientState.image=singlePassSsrAmbient_[context.currentFrame].image.image;
        singlePassResources[2]=graph.importImage("character-single-pass-ssr-ambient",ambientState);
    }
    std::optional<RenderGraph::ResourceId> opaqueStorage;
    if (opaqueRadianceActive_) {
        const auto slot = static_cast<unsigned>(context.currentFrame);
        const auto& buffer = opaqueRadiance_->buffer(slot);
        rhi::BufferBarrierDesc state{};
        state.buffer = buffer.buffer;
        state.size = buffer.size;
        state.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        opaqueStorage = graph.importBuffer("character-opaque-radiance",state);
        const auto clear = graph.addCommandPass("character-opaque-radiance-clear",
            [this,slot](rhi::ICommandRecorder& commands) { opaqueRadiance_->recordClear(commands,slot); });
        graph.use(clear,*opaqueStorage,RenderGraphUsage::Storage,true);
    }
    const auto prepass=graph.addGraphicsPass("character-opaque-depth",overlayBegin,[this,frozenContext,frozenInstances](rhi::ICommandRecorder& commands){
        recordOverlayDepth(*frozenContext,*frozenInstances,commands);
    });
    useReferenceVisibility(prepass);
    if (opaqueStorage) graph.use(prepass,*opaqueStorage,RenderGraphUsage::FragmentStorage,true);

    if(snapshotMultisampling_){
        for(unsigned i=0;i<3;++i)graph.attachment(prepass,snapshotSources[i],i==1?RenderGraphUsage::DepthAttachment:RenderGraphUsage::ColorAttachment,
            i==1?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        snapshotMultisampling_->schedule(graph,context.currentFrame,context.currentFrame,snapshotSources,{snapshotColor,snapshotDepth,overlayDepth},"character-opaque-resolve");
    }else{
        graph.attachment(prepass,overlayDepth,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(prepass,snapshotColor,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(prepass,snapshotDepth,RenderGraphUsage::DepthAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        if(singlePassOpaquePrepared_)for(const auto& resource:singlePassResources)
            graph.attachment(prepass,*resource,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    std::optional<RenderGraph::ResourceId> radianceStatisticsResource;
    if(surfaceRadiance_&&surfaceRadiance_->statisticsEnabled()){
        const auto& buffer=surfaceRadiance_->statisticsBuffer(context.currentFrame);rhi::BufferBarrierDesc initial{};
        initial.buffer=buffer.buffer;initial.size=buffer.size;initial.dstStageMask=VK_PIPELINE_STAGE_HOST_BIT;initial.dstAccessMask=VK_ACCESS_HOST_WRITE_BIT;
        radianceStatisticsResource=graph.importBuffer("character-radiance-statistics",initial);
        graph.use(prepass,*radianceStatisticsResource,RenderGraphUsage::FragmentStorage,true);
    }
    std::array<RenderGraph::ResourceId,SurfaceRadianceCache::kAttachments> radianceResources{};
    if(surfaceRadiance_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind){
        rhi::ImageBarrierDesc initial;initial.image=surfaceRadiance_->texture(context.currentFrame,kind).image.image;
        radianceResources[kind]=graph.importImage("character-surface-radiance-"+std::to_string(kind),initial);
        graph.attachment(prepass,radianceResources[kind],RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    graph.use(prepass,resources.shadow,RenderGraphUsage::Sampled,false);
    graph.use(prepass,jointResource,RenderGraphUsage::VertexStorage,false);
    graph.use(prepass,morphTargetResource,RenderGraphUsage::VertexStorage,false);
    graph.use(prepass,morphWeightResource,RenderGraphUsage::VertexStorage,false);
    graph.use(prepass,boundsResource,RenderGraphUsage::FragmentStorage,false);
    graph.use(prepass,instanceResource,RenderGraphUsage::VertexStorage,false);
    if(objectRecordsResource)graph.use(prepass,*objectRecordsResource,RenderGraphUsage::FragmentStorage,false);
    if(objectAtlasResource)graph.use(prepass,*objectAtlasResource,RenderGraphUsage::Sampled,false);
    graph.use(prepass,lightResource,RenderGraphUsage::FragmentStorage,false);
    if(grid)graph.use(prepass,*grid,RenderGraphUsage::FragmentStorage,false);
    graph.use(prepass,clusterHeaderResource,RenderGraphUsage::FragmentStorage,false);
    graph.use(prepass,clusterIndexResource,RenderGraphUsage::FragmentStorage,false);
    if(skinnedResource)graph.use(prepass,*skinnedResource,RenderGraphUsage::VertexStorage,false);
    for(std::uint32_t key=0;key<meshResourceCount_;++key){graph.use(prepass,vertexResources[key],RenderGraphUsage::VertexBuffer,false);graph.use(prepass,indexResources[key],RenderGraphUsage::IndexBuffer,false);}
    outlineFeature_.declarePasses(graph,resources,context,board);
    const auto& outlineMaskResource=board.require(characterOutline);
    board.publish(characterReflectionInputs, CharacterReflectionInputs{snapshotDepth,overlayDepth,snapshotColor,gpuTransparentResource});
    reflectionFeature_.declarePasses(graph,resources,context,board);
    const auto& reflectionResource=board.require(characterReflection);
    std::optional<RenderGraph::ResourceId> conservativeIndirectResource,conservativeReady;
    if(mainDepthSplitActive(context)){
        mainDepthSplitRecorded_[context.currentFrame]=true;
        const auto slot=context.currentFrame;auto& frame=conservativeFrames_[slot];const auto ticket=frame.ticket;
        const auto prepare=graph.addGraphicsPass("character-main-depth",conservativeDepthPass(context),
            [this,frozenContext,frozenInstances,mainCounters](rhi::ICommandRecorder& commands){
                recordDepthCoverage(*frozenContext,*frozenInstances,commands,DepthCoverageMode::MainPrefill,
                    frozenContext->submissionCounters?mainCounters.get():nullptr);
            });
        graph.attachment(prepare,resources.color,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        graph.attachment(prepare,resources.normal,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if(context.displayMaskEnabled)graph.attachment(prepare,resources.displayMask,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        graph.attachment(prepare,resources.depth,RenderGraphUsage::DepthAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        for(const auto resource:{jointResource,morphTargetResource,morphWeightResource,instanceResource})graph.use(prepare,resource,RenderGraphUsage::VertexStorage,false);
        if(skinnedResource)graph.use(prepare,*skinnedResource,RenderGraphUsage::VertexStorage,false);
        for(std::uint32_t key=0;key<meshResourceCount_;++key){graph.use(prepare,vertexResources[key],RenderGraphUsage::VertexBuffer,false);graph.use(prepare,indexResources[key],RenderGraphUsage::IndexBuffer,false);}
        const auto hierarchy=graph.addResource("character-conservative-hierarchy");
        const auto reduce=graph.addCommandPass("character-depth-hierarchy",[this,frozenContext](rhi::ICommandRecorder& commands){recordConservativeHierarchy(commands,*frozenContext);});
        graph.use(reduce,resources.depth,RenderGraphUsage::ComputeSampled,false);graph.write(reduce,hierarchy);
        const auto input=importHostStorage(graph,"character-occlusion-source",frame.source);
        const auto& output=frame.commands->output(0);rhi::BufferBarrierDesc result{};result.buffer=output.buffer;result.size=output.size;
        result.dstStageMask=VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;result.dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        conservativeIndirectResource=graph.importBuffer("character-occlusion-output",result);
        auto* owner=frame.commands.get();const auto cull=graph.addCommandPass("character-occlusion",[owner,ticket](rhi::ICommandRecorder& commands){owner->record(commands,*ticket);});
        graph.read(cull,hierarchy);graph.use(cull,input,RenderGraphUsage::Storage,false);graph.use(cull,*conservativeIndirectResource,RenderGraphUsage::Storage,true);
        // The split owner publishes sampling-to-depth-loading and color WAW.
        // Logical reads order this explicit transition before the color pass.
        const auto resume=graph.addCommandPass("character-main-depth-resume",[this,frozenContext](rhi::ICommandRecorder& commands){
            const auto& context = *frozenContext;
            const auto colorCount = mainPassDescription_->attachments.size() - 1;
            const std::vector<VkImage> colors(context.sceneColorImages.begin(),
                context.sceneColorImages.begin() + colorCount);
            mainDepthSplit_->beforeColor(commands,context.sceneDepthImage,colors);
        });
        graph.read(resume,hierarchy);graph.read(resume,*conservativeIndirectResource);graph.read(resume,resources.depth);
        conservativeReady=graph.addResource("character-main-depth-ready");graph.write(resume,*conservativeReady);
    }
    std::optional<RenderGraph::ResourceId> radianceSelectedResource;
    if(radianceSelectionActive(context)){
        const auto& predicate=surfaceRadiance_->selectionBuffer(static_cast<unsigned>(context.currentFrame));
        const auto flag=importHostStorage(graph,"character-radiance-predicate",predicate);
        (void)radianceValidationDescription(context);
        rhi::ImageBarrierDesc depthInitial{};depthInitial.image=radianceValidationDepth_.at(context.currentFrame).image.image;
        depthInitial.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;
        const auto depthReplay=graph.importImage("character-radiance-depth-replay",depthInitial);
        const auto copy=graph.addCommandPass("character-radiance-depth-copy",[this,frozenContext](rhi::ICommandRecorder& commands){recordRadianceDepthCopy(commands,*frozenContext);});
        graph.read(copy,*conservativeReady);graph.read(copy,resources.depth);
        graph.attachment(copy,depthReplay,RenderGraphUsage::DepthAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        graph.use(copy,flag,RenderGraphUsage::FragmentStorage,true);
        const auto validate=graph.addGraphicsPass("character-radiance-validation",radianceValidationDescription(context),
            [this,frozenContext,frozenInstances](rhi::ICommandRecorder& commands){
                recordDepthCoverage(*frozenContext,*frozenInstances,commands,DepthCoverageMode::RadianceValidation);
            });
        graph.read(validate,*conservativeReady);graph.use(validate,*conservativeIndirectResource,RenderGraphUsage::IndirectBuffer,false);
        graph.attachment(validate,depthReplay,RenderGraphUsage::DepthAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        graph.use(validate,flag,RenderGraphUsage::FragmentStorage,true);
        graph.use(validate,radianceResources[3],RenderGraphUsage::Sampled,false);
        for(auto resource:{jointResource,morphTargetResource,morphWeightResource,instanceResource})graph.use(validate,resource,RenderGraphUsage::VertexStorage,false);
        if(skinnedResource)graph.use(validate,*skinnedResource,RenderGraphUsage::VertexStorage,false);
        for(std::uint32_t key=0;key<meshResourceCount_;++key){graph.use(validate,vertexResources[key],RenderGraphUsage::VertexBuffer,false);graph.use(validate,indexResources[key],RenderGraphUsage::IndexBuffer,false);}
        auto& frame=conservativeFrames_[context.currentFrame];const auto& output=frame.selection->output(0);
        rhi::BufferBarrierDesc initial{};initial.buffer=output.buffer;initial.size=output.size;initial.dstStageMask=VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;initial.dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        radianceSelectedResource=graph.importBuffer("character-radiance-selected-commands",initial);
        const auto choose=graph.addCommandPass("character-radiance-selection",[this,frozenContext](rhi::ICommandRecorder& commands){recordRadianceSelection(commands,*frozenContext);});
        graph.use(choose,flag,RenderGraphUsage::Storage,true);graph.use(choose,*conservativeIndirectResource,RenderGraphUsage::Storage,false);
        graph.use(choose,*radianceSelectedResource,RenderGraphUsage::Storage,true);
    }
    const auto main = graph.addGraphicsPass("character-main", mainPassDescription(context), [this, frozenContext, mainCounters, frozenInstances](rhi::ICommandRecorder& commands) {
        const auto& context = *frozenContext;
        recordMainDraws(context, 0, frozenInstances.get(), 0, static_cast<std::size_t>(-1),
            &commands, context.submissionCounters != nullptr ? mainCounters.get() : nullptr);
    }, [this,frozenContext, mainCounters, stageCounters](rhi::ICommandRecorder& commands) {
        const auto& context = *frozenContext;
        for (const auto& counters : *stageCounters) {
            mainCounters->drawCalls += counters.drawCalls;
            mainCounters->indirectDrawCalls += counters.indirectDrawCalls;
            mainCounters->descriptorSetBinds += counters.descriptorSetBinds;
            mainCounters->pipelineBinds += counters.pipelineBinds;
            mainCounters->pushConstantUpdates += counters.pushConstantUpdates;
        }
        if (context.submissionCounters != nullptr) {
            context.submissionCounters->instances += mainCounters->instances;
            context.submissionCounters->visibleInstances += mainCounters->visibleInstances;
            context.submissionCounters->drawCalls += mainCounters->drawCalls;
            context.submissionCounters->indirectDrawCalls += mainCounters->indirectDrawCalls;
            context.submissionCounters->descriptorSetBinds += mainCounters->descriptorSetBinds;
            context.submissionCounters->pipelineBinds += mainCounters->pipelineBinds;
            context.submissionCounters->pushConstantUpdates += mainCounters->pushConstantUpdates;
        }
        if(surfaceRadiance_)surfaceRadiance_->recordStatisticsReady(commands,static_cast<unsigned>(context.currentFrame));
        recordShadowHistoryReadback(commands,static_cast<unsigned>(context.currentFrame));
        if (context.gpuTimingEnabled)
            commands.writeTimestamp(context.timestampQueryPool, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    });
    std::vector<std::function<void(rhi::ICommandRecorder&)>> mainChunks;
    for (std::size_t chunk = 0; chunk <= transparentChunks; ++chunk) {
        const auto count = frozenInstances->visibleIndices.size();
        const auto first = chunk == 0 ? 0 : count * (chunk - 1) / transparentChunks;
        const auto end = chunk == 0 ? 0 : count * chunk / transparentChunks;
        mainChunks.push_back([this, frozenContext, stageCounters, chunk, first, end, frozenInstances](rhi::ICommandRecorder& commands) {
            recordMainDraws(*frozenContext, chunk == 0 ? 4U : 3U, frozenInstances.get(), first, end - first,
                &commands, frozenContext->submissionCounters != nullptr ? &(*stageCounters)[chunk] : nullptr);
        });
    }
    if (orderedStencilPipelines_.empty()) graph.setRecordingChunks(main, std::move(mainChunks));
    useReferenceVisibility(main);
    graph.use(main, overlayDepth,RenderGraphUsage::Sampled,false);
    graph.use(main,snapshotColor,RenderGraphUsage::Sampled,false);
    if(frozenInstances->singlePassOpaqueActive){
        graph.use(main,snapshotDepth,RenderGraphUsage::Sampled,false);
        for(const auto& resource:singlePassResources)
            graph.use(main,*resource,RenderGraphUsage::Sampled,false);
    }
    if(radianceStatisticsResource)graph.use(main,*radianceStatisticsResource,RenderGraphUsage::FragmentStorage,true);
    if (opaqueStorage) graph.use(main,*opaqueStorage,RenderGraphUsage::FragmentStorage,false);
    if(surfaceRadiance_)for(auto resource:radianceResources)graph.use(main,resource,RenderGraphUsage::Sampled,false);
    if(reflectionResource)graph.read(main,*reflectionResource);
    if(fogResource){
        graph.use(main,*fogResource,RenderGraphUsage::FragmentStorage,false);
        if(generatedFog)graph.use(main,*generatedFog,RenderGraphUsage::Sampled,false);
        if(snapshotMultisampling_)graph.use(main,snapshotSources[2],RenderGraphUsage::Sampled,false);
    }
    if(outlineMaskResource)graph.use(main,*outlineMaskResource,RenderGraphUsage::Sampled,false);
    graph.use(main, resources.shadow, RenderGraphUsage::Sampled, false);
    if(gpuTransparentResource)graph.use(main,*gpuTransparentResource,RenderGraphUsage::IndexBuffer,false);
    if (indirectResource) graph.use(main, *indirectResource, RenderGraphUsage::IndirectBuffer, false);
    if(conservativeIndirectResource)graph.use(main,*conservativeIndirectResource,RenderGraphUsage::IndirectBuffer,false);
    if(conservativeReady)graph.read(main,*conservativeReady);
    if(radianceSelectedResource)graph.use(main,*radianceSelectedResource,RenderGraphUsage::IndirectBuffer,false);
    graph.use(main, boundsResource, RenderGraphUsage::FragmentStorage, false);
    graph.use(main,instanceResource,RenderGraphUsage::VertexStorage,false);
    if(objectRecordsResource)graph.use(main,*objectRecordsResource,RenderGraphUsage::FragmentStorage,false);
    if(objectAtlasResource)graph.use(main,*objectAtlasResource,RenderGraphUsage::Sampled,false);
    graph.use(main, lightResource, RenderGraphUsage::FragmentStorage, false);
    if(grid)graph.use(main,*grid,RenderGraphUsage::FragmentStorage,false);
    graph.use(main, clusterHeaderResource, RenderGraphUsage::FragmentStorage, false);
    graph.use(main, clusterIndexResource, RenderGraphUsage::FragmentStorage, false);
    for (std::uint32_t meshKey = 0; meshKey < meshResourceCount_; ++meshKey) {
        graph.use(main, vertexResources[meshKey], RenderGraphUsage::VertexBuffer, false);
        graph.use(main, indexResources[meshKey], RenderGraphUsage::IndexBuffer, false);
    }
    graph.use(main, jointResource, RenderGraphUsage::VertexStorage, false);
    graph.use(main,morphTargetResource,RenderGraphUsage::VertexStorage,false);
    graph.use(main,morphWeightResource,RenderGraphUsage::VertexStorage,false);
    if (skinnedResource) graph.use(main, *skinnedResource, RenderGraphUsage::VertexStorage, false);
    graph.attachment(main, resources.color, RenderGraphUsage::ColorAttachment,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    graph.attachment(main, resources.depth, RenderGraphUsage::DepthAttachment,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    graph.attachment(main, resources.normal, RenderGraphUsage::ColorAttachment,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if(context.displayMaskEnabled){
        if(resources.displayMask==UINT32_MAX)throw std::invalid_argument("Display transform requires an imported view mask");
        graph.attachment(main,resources.displayMask,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    if(motionPass_&&context.motionOutput){
        if(resources.motion==UINT32_MAX||resources.motionSurfaceDepth==UINT32_MAX)
            throw std::invalid_argument("Motion-enabled renderer requires imported view outputs");
        const auto pass=graph.addCommandPass("character-motion",[this,frozenContext,draws=motionDraws_](rhi::ICommandRecorder& commands){
            motionPass_->record(commands,frozenContext->currentFrame,frozenContext->imageIndex,frozenContext->renderExtent,draws);
        });
        declareMotionInputs(graph,pass,context,geometry,outlineMaskResource);
        graph.attachment(pass,resources.depth,RenderGraphUsage::DepthReadAttachment,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        graph.attachment(pass,resources.motion,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(pass,resources.motionSurfaceDepth,RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

void CharacterSceneRenderer::recordScene(const RenderContext& context) {
    if (!instanceSnapshot_) throw std::logic_error("Direct recording requires a prepared snapshot");
    instanceSnapshot_->validateForRecording();
    if(viewFog_){
        RenderGraph fogGraph;
        RenderGraphBlackboard board;
        viewFog_->declarePasses(fogGraph,{},context,board);
        const auto& [parameterResource,generated]=board.require(characterFog);
        const auto parameters=parameterResource.value();
        const auto surface=fogGraph.addPass("character-view-fog-ready");
        fogGraph.use(surface,parameters,RenderGraphUsage::FragmentStorage,false);
        if(generated)fogGraph.use(surface,*generated,RenderGraphUsage::Sampled,false);
        std::string error;
        if(!fogGraph.compile(error))throw std::logic_error(error);
        fogGraph.execute(context.commands);
    }
    if(surfaceRadiance_&&surfaceRadiance_->statisticsEnabled()){const auto& buffer=surfaceRadiance_->statisticsBuffer(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_HOST_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT});}
    if(!irradianceFrameBuffers_.empty()){
        const auto& buffer=irradianceFrameBuffers_.at(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_HOST_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
    }
    for(const auto* buffer:{&morphTargetBuffer_,&morphWeightBuffers_[context.currentFrame],&jointBuffers_[context.currentFrame],&instanceBuffers_[context.currentFrame]})
        context.commands->bufferBarrier({buffer->buffer,0,buffer->size,VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_HOST_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
    if(const auto ticket=gpuTransparentTickets_[context.currentFrame]){
        gpuTransparentSort_->record(*context.commands,*ticket);const auto& buffer=gpuTransparentSort_->indices(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_INDEX_READ_BIT});
    }
    recordComputeSkinning(context);
    if(referenceDepthActive()){
        context.commands->beginRenderPass(referenceSceneDepth_->begin(context.currentFrame));
        recordDepthCoverage(context,*instanceSnapshot_,*context.commands,DepthCoverageMode::ReferenceDepth);
        context.commands->endRenderPass();
        pendingReferenceDepth_=ReferenceDepthSubmission{context.currentFrame,referenceVisibilityActive(),referenceObjectVisibilityActive(),0};
    }
    recordShadowPass(context);
    if(!instanceSnapshot_->objectShadowPages.empty()){
        context.commands->beginRenderPass(objectShadowAtlas_->beginDescription());
        recordObjectShadows(context,*instanceSnapshot_,*context.commands);
        context.commands->endRenderPass();
        context.commands->imageBarrier({objectShadowAtlas_->image().image,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,1,VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_IMAGE_ASPECT_DEPTH_BIT});
    }
    if(referenceObjectVisibilityActive()){
        const auto slot=context.currentFrame;
        if(!instanceSnapshot_->objectShadowPages.empty())
            for(const auto image:{referenceSceneDepth_->rasterImage(slot),referenceSceneDepth_->packedNormalImage(slot),referenceSceneDepth_->objectIdImage(slot)})
                context.commands->imageBarrier({image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
        recordReferenceObjectVisibility(*context.commands,slot,*instanceSnapshot_);
    }
    context.commands->imageBarrier({context.shadowImage,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,1,VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_IMAGE_ASPECT_DEPTH_BIT});
    const auto& bounds=shadowBounds_[context.currentFrame];
    context.commands->bufferBarrier({bounds->buffer().buffer,0,bounds->depthBoundsBytes(),VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_SHADER_WRITE_BIT});
    bounds->record(*context.commands);
    recordShadowHistoryReady(*context.commands,static_cast<unsigned>(context.currentFrame));
    if (opaqueRadianceActive_) opaqueRadiance_->recordClear(*context.commands,static_cast<unsigned>(context.currentFrame));
    context.commands->bufferBarrier({bounds->buffer().buffer,0,bounds->depthBoundsBytes(),VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
    if(objectShadowPrepared_)context.commands->bufferBarrier({bounds->buffer().buffer,bounds->objectRecordsOffset(),bounds->buffer().size-bounds->objectRecordsOffset(),
        VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_HOST_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
    rhi::RenderPassBeginDesc begin{};begin.renderPass=snapshotPass();begin.framebuffer=snapshotFramebuffer(context.currentFrame);begin.extent=context.renderExtent;
    VkClearValue color{};VkClearValue linear{};linear.color.float32[0]=100000;VkClearValue depth{};depth.depthStencil={1,0};begin.clearValues=snapshotMultisampling_?std::vector<VkClearValue>{color,depth,linear}:std::vector<VkClearValue>{color,linear,depth};
    if(surfaceRadiance_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)begin.clearValues.push_back(SurfaceRadianceCache::clearValue(kind));
    else if(singlePassOpaquePrepared_)for(unsigned kind=0;kind<3;++kind)begin.clearValues.push_back(VkClearValue{});
    context.commands->beginRenderPass(begin);recordOverlayDepth(context,*instanceSnapshot_,*context.commands);context.commands->endRenderPass();
    if(instanceSnapshot_->singlePassOpaqueActive){
        const auto slot=context.currentFrame;
        for(const auto image:{singlePassNormal_[slot].image.image,singlePassSsrResponse_[slot].image.image,singlePassSsrAmbient_[slot].image.image})
            context.commands->imageBarrier({image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
        context.commands->imageBarrier({overlayDepthAttachments_[slot].image,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,1,
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_IMAGE_ASPECT_DEPTH_BIT});
    }
    if (opaqueRadianceActive_) opaqueRadiance_->recordPublish(*context.commands,static_cast<unsigned>(context.currentFrame));
    if(snapshotMultisampling_)snapshotMultisampling_->recordResolve(*context.commands,context.currentFrame,context.currentFrame);
    if(surfaceRadiance_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)
        context.commands->imageBarrier({surfaceRadiance_->texture(context.currentFrame,kind).image.image,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});

    if(surfaceRadiance_&&surfaceRadiance_->statisticsEnabled()){const auto& buffer=surfaceRadiance_->statisticsBuffer(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT});}
    if(screenReflectionPrepared()&&reflectionActive_[context.currentFrame]){
        const auto slot=context.currentFrame;
        if(screenReflectionTemporalPrepared()){
            context.commands->imageBarrier({overlayDepthAttachments_[slot].image,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,1,
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT,VK_IMAGE_ASPECT_DEPTH_BIT});
            motionPass_->recordToFramebuffer(*context.commands,slot,reflectionMotionFramebuffer(slot),context.renderExtent,reflectionMotionDraws_);
            context.commands->imageBarrier({motionTarget_->image().image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
        }
        if(projectedHistoryLayerPass_){
            context.commands->imageBarrier({overlaySceneDepth_[slot].image.image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
            context.commands->beginRenderPass(projectedHistoryLayerBegin(context));
            recordMainDraws(context,3,instanceSnapshot_.get(),0,static_cast<std::size_t>(-1),context.commands,nullptr,true);
            context.commands->endRenderPass();
        }
        for(const auto image:{overlaySceneDepth_[slot].image.image,opaqueSceneColor_[slot].image.image})context.commands->imageBarrier({image,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
        if(projectedReflectionHistoryPrepared_&&reflectionHistoryAvailable(slot)){
            const auto publishPrevious=[&](VkImage image){context.commands->imageBarrier({image,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});};
            publishPrevious(opaqueSceneColor_[reflectionHistorySlot_].image.image);
            if(projectedHistoryLayerPass_)publishPrevious(projectedHistoryLayer_[reflectionHistorySlot_].image.image);
        }
        recordScreenReflection(*context.commands,slot,{overlaySceneDepth_[slot].view,opaqueSceneColor_[slot].view,context.renderExtent.width,context.renderExtent.height},
            reflectionViews_[slot],reflectionSettings_[slot]);
    }

    if(instanceSnapshot_->buffers.outlineMaskImage){
        rhi::RenderPassBeginDesc mask{};mask.renderPass=outlineMaskPass_;
        mask.framebuffer=instanceSnapshot_->buffers.outlineMaskFramebuffer;mask.extent=instanceSnapshot_->buffers.outlineMaskExtent;
        mask.clearValues={VkClearValue{}};
        context.commands->beginRenderPass(mask);recordOutlineMask(context,*instanceSnapshot_,*context.commands);context.commands->endRenderPass();
    }
    recordConservativeOcclusion(context,*instanceSnapshot_);
    if(radianceSelectionActive(context)){
        const auto& predicate=surfaceRadiance_->selectionBuffer(static_cast<unsigned>(context.currentFrame));
        context.commands->bufferBarrier({predicate.buffer,0,predicate.size,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_HOST_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT});
        recordRadianceDepthCopy(*context.commands,context);
        context.commands->beginRenderPass(radianceValidationDescription(context));
        recordDepthCoverage(context,*instanceSnapshot_,*context.commands,DepthCoverageMode::RadianceValidation);
        context.commands->endRenderPass();recordRadianceSelection(*context.commands,context);
    }

    recordMainPass(context);
}

void CharacterSceneRenderer::onUnload(const RenderContext& context) {
    if (graphicsPreparation_.valid()) {
        try { graphicsPreparation_.get(); }
        catch (...) { /* A discarded renderer still owns partial resources. */ }
    }
    graphicsPreparationContext_.reset();
    temporalView_.clear();
    motionPoses_.clear();motionPoseScratch_.clear();state_.temporalFrame=nullptr;
    (void)context;
    loadJobs_.clear();loadInitialized_=false;destroyResources();
    transparencyScratch_={};transparentTopologies_.clear();preparationWorkers_=nullptr;
    clusteredLightGrid_.reset();
    faceSdfHeadNode_.reset();faceSdfTextureCount_=0;
}

void CharacterSceneRenderer::appendHudText(std::ostringstream& text) const {
    std::array<std::size_t, 10> materialClassCounts{};
    const AssetMaterial* faceProfile = nullptr;
    const AssetMaterial* hairProfile = nullptr;
    for (const AssetMaterial& material : asset_.materials) {
        const std::size_t classIndex = static_cast<std::size_t>(
            material.materialClass);
        if (classIndex < materialClassCounts.size()) {
            ++materialClassCounts[classIndex];
        }
        if (material.materialClass == AssetMaterialClass::Face) {
            faceProfile = &material;
        } else if (material.materialClass == AssetMaterialClass::Hair) {
            hairProfile = &material;
        }
    }
    std::string animationName = "NONE";
    float animationDuration = 0.0F;
    float animationPlayhead = 0.0F;
    if (!asset_.animations.empty()) {
        const AssetAnimation& animation = asset_.animations[animationIndex_];
        animationName = animation.name.empty() ? "UNNAMED" : animation.name;
        animationDuration =
            std::max(animation.endTime - animation.startTime, 0.0F);
        if (animationDuration > 1.0e-8F) {
            animationPlayhead = std::fmod(
                std::max(animationTime_, 0.0F),
                animationDuration);
        }
    }
    text << "ANIM : " << animationName << "  "
         << std::fixed << std::setprecision(2)
         << animationPlayhead << '/' << animationDuration << " S  "
         << (animationPlaying_ ? "PLAYING" : "PAUSED") << '\n';
    text << "MAT V1: SKIN " << materialClassCounts[1]
         << " FACE " << materialClassCounts[2]
         << " HAIR " << materialClassCounts[3]
         << " FABRIC " << materialClassCounts[4]
         << " METAL " << materialClassCounts[5]
         << " EYE " << materialClassCounts[6]
         << " OVERLAY " << materialClassCounts[7] << '\n';
    if (faceProfile != nullptr && hairProfile != nullptr) {
        text << "MAT PARAM: FACE T" << faceProfile->styleParameters[0]
             << " S" << faceProfile->styleParameters[2]
             << " R" << faceProfile->styleParameters[3]
             << " | HAIR T" << hairProfile->styleParameters[0]
             << " S" << hairProfile->styleParameters[2]
             << " R" << hairProfile->styleParameters[3] << '\n';
    }
}

const RendererSceneState* CharacterSceneRenderer::sceneState() const noexcept {
    return &state_;
}

void CharacterSceneRenderer::restartPlayback() {
    animationTime_ = 0.0F;
    animationPlaying_ = true;
}

void CharacterSceneRenderer::setPlaybackPlaying(const bool playing) {
    animationPlaying_ = playing;
    if (playing) {
        animationTime_ = 0.0F;
    }
}

void CharacterSceneRenderer::appendCaptureManifestFields(
    std::ostream& json) const {
    const auto reportPrecision=json.precision();
    const std::string animationName = asset_.animations.empty()
        ? std::string()
        : asset_.animations[animationIndex_].name;
    std::size_t triangles=0,skinned=0,transparent=0;
    std::uint64_t preparedSkinningVertices=0,skinningOutputBytes=0;
    if(computeSkinningEnabled_)for(const auto& buffer:skinnedVertexBuffers_)skinningOutputBytes+=buffer.size;
    if(computeSkinningEnabled_)for(const auto& dispatch:skinningDispatches_)
        preparedSkinningVertices+=std::uint64_t(dispatch.parameters.vertexCount)*dispatch.parameters.instanceCount;
    const auto& instances=instanceSnapshot_?instanceSnapshot_->instances:sceneInstances_;
    for(const auto& instance:instances){
        const auto& mesh=instance.meshKey==0?asset_:additionalResources_[instance.meshKey-1]->asset;
        triangles+=mesh.indices.size()/3;if(mesh.hasSkin)skinned+=mesh.vertices.size();
        for(const auto& primitive:mesh.primitives)if(mesh.materials[primitive.materialIndex].alphaMode==AssetAlphaMode::Blend
            &&!opaqueSurfaceOverlay(mesh.materials[primitive.materialIndex]))transparent+=primitive.indexCount/3;
    }
    const auto selected=surfaceRadiance_?surfaceRadiance_->selectionStatistics():SurfaceRadianceCache::SelectionStatistics{};
    json << "  \"surfaceRadianceSelection\": {\"enabled\": " << (surfaceRadiance_&&surfaceRadiance_->selectionEnabled()?"true":"false")
         << ", \"prepared\": " << (conservativeFrames_[currentFrame_].selectionTicket?"true":"false")
         << ", \"frames\": " << selected.frames << ", \"fastFrames\": " << selected.fastFrames << ", \"fullFrames\": " << selected.fullFrames
         << ", \"fastDraws\": " << selected.fastDraws << ", \"fullDraws\": " << selected.fullDraws
         << ", \"lastFastDraws\": " << selected.lastFastDraws << ", \"lastFullDraws\": " << selected.lastFullDraws
         << ", \"fastWitnesses\": " << selected.fastWitnesses << ", \"fullWitnesses\": " << selected.fullWitnesses
         << ", \"lastFastWitnesses\": " << selected.lastFastWitnesses << ", \"lastFullWitnesses\": " << selected.lastFullWitnesses
         << ", \"lastGlobalReasons\": " << selected.lastGlobalReasons
         << ", \"lastFallback\": " << (selected.lastFallback?"true":"false") << ", \"fallback\": " << std::quoted(radianceSelectionFallback_) << "},\n";
    const auto statistics=surfaceRadiance_?surfaceRadiance_->statistics():SurfaceRadianceCache::Statistics{};
    json << "  \"surfaceRadianceStatistics\": {\"enabled\": " << (surfaceRadiance_&&surfaceRadiance_->statisticsEnabled()?"true":"false")
         << ", \"bytes\": " << (surfaceRadiance_?surfaceRadiance_->statisticsBytes():0)
         << ", \"frames\": " << statistics.frames << ", \"producerStores\": " << statistics.producerStores
         << ", \"consumerVisits\": " << statistics.consumerVisits << ", \"eligibleRequests\": " << statistics.eligibleRequests
         << ", \"pixelMatches\": " << statistics.pixelMatches << ", \"quadMatches\": " << statistics.quadMatches
         << ", \"sampleSpacing\": " << ((kSurfaceRadianceFrameSelection&&kSurfaceRadianceDiagnostics)?32:1)
         << ", \"failureAttempts\": " << (surfaceRadiance_?surfaceRadiance_->lastDiagnosticAttempts():0)
         << ", \"failureCapacity\": " << (surfaceRadiance_?surfaceRadiance_->diagnosticRecordCapacity():0)
         << ", \"failureSamples\": [";
    if(surfaceRadiance_){bool first=true;for(const auto& record:surfaceRadiance_->diagnosticRecords()){
        if(!first)json << ',';first=false;json << '[';for(unsigned i=0;i<record.size();++i){if(i)json << ',';json << record[i];}json << ']';}}
    json << "]" << ", \"overflow\": " << (statistics.overflow?"true":"false") << "},\n";
    json << "  \"uniqueMeshes\": " << additionalResources_.size()+1 << ",\n"
         << "  \"singlePassOpaquePrepared\": " << (singlePassOpaquePrepared_?"true":"false") << ",\n"
         << "  \"singlePassOpaqueActive\": " << (singlePassOpaqueActive_?"true":"false") << ",\n"
         << "  \"opaqueRadiancePrepared\": " << (opaqueRadiance_?"true":"false") << ",\n"
         << "  \"opaqueRadianceActive\": " << (opaqueRadianceActive_?"true":"false") << ",\n"
         << "  \"opaqueRadianceBytes\": " << (opaqueRadiance_?opaqueRadiance_->buffer(0).size*kMaxFramesInFlight:0) << ",\n"
         << "  \"surfaceRadiancePrepared\": " << (surfaceRadiance_?"true":"false") << ",\n"
         << "  \"surfaceRadianceBytes\": " << (surfaceRadiance_?surfaceRadiance_->bytes():0) << ",\n"
         << "  \"surfaceRadianceIdentityVersion\": 1,\n"
         << "  \"shadowHistoryPrepared\": " << (shadowHistory_?"true":"false") << ",\n"
         << "  \"shadowHistoryBytes\": " << (shadowHistory_?shadowHistory_->bytes():0) << ",\n"
         << "  \"shadowHistorySampledRequests\": " << shadowHistoryRequests_ << ",\n"
         << "  \"shadowHistorySampledEligible\": " << shadowHistoryEligible_ << ",\n"
         << "  \"shadowHistorySampledHits\": " << shadowHistoryHits_ << ",\n"
         << "  \"loadedResourceIdentityEntries\": " << loadedResourceMeshKeys_.size() << ",\n"
         << "  \"sceneTransformCachedNodes\": " << sceneTransforms_.statistics().nodes << ",\n"
         << "  \"sceneTransformReusedWorld\": " << sceneTransforms_.statistics().reusedWorld << ",\n"
         << "  \"sceneTransformLocalEvaluations\": " << sceneTransforms_.statistics().localEvaluations << ",\n"
         << "  \"sceneTransformFallback\": " << (sceneTransforms_.statistics().legacyFallback?"true":"false") << ",\n"
         << "  \"bindPoseCacheEntries\": " << loadedBindPoses_.size() << ",\n"
         << "  \"bindPoseCachedCopies\": " << bindPoseCachedCopies_ << ",\n"
         << "  \"bindPoseSharedInstances\": " << bindPoseSharedInstances_ << ",\n"
         << "  \"computeSkinningPreparedDispatches\": " << (computeSkinningEnabled_?skinningDispatches_.size():0) << ",\n"
         << "  \"computeSkinningPreparedVertices\": " << preparedSkinningVertices << ",\n"
         << "  \"computeSkinningVertexWords\": " << GpuSkinnedVertex::wordCount << ",\n"
         << "  \"shadowBoundsTilesPerGroup\": " << (shadowBounds_.at(currentFrame_)?shadowBounds_.at(currentFrame_)->tilesPerGroup():0) << ",\n"
         << "  \"computeSkinningOutputBytes\": " << skinningOutputBytes << ",\n"
         << "  \"gpuTransparentSortingPrepared\": " << (gpuTransparentTickets_[currentFrame_]?"true":"false") << ",\n"
         << "  \"gpuTransparentSortingBytes\": " << (gpuTransparentSort_?gpuTransparentSort_->bytes():0) << ",\n"
         << "  \"gpuTransparentSortingVertices\": " << (gpuTransparentTickets_[currentFrame_]?gpuTransparentTickets_[currentFrame_]->vertexCount:0) << ",\n"
         << "  \"gpuTransparentSortingFallback\": " << std::quoted(gpuTransparentFallback_) << ",\n"
         << "  \"defaultIsolationPipelines\": " << defaultIsolationPipelines_.size() << ",\n"
         << "  \"defaultIsolationSelected\": " << (qaIsolationMode_==0&&!defaultIsolationPipelines_.empty()?"true":"false") << ",\n"
         << "  \"defaultIsolationFallback\": " << std::quoted(defaultIsolationFallback_) << ",\n"
         << "  \"computedMaterialViewPipelines\": " << computedMaterialViewPipelines_.size() << ",\n"
         << "  \"computedMaterialViewFrameEligible\": " << (computedMaterialViewFrame_.at(currentFrame_)?"true":"false") << ",\n"
         << "  \"computedMaterialViewRequestsTotal\": " << computedMaterialViewRequests_.load(std::memory_order_relaxed) << ",\n"
         << "  \"computedMaterialViewSelectionsTotal\": " << computedMaterialViewSelections_.load(std::memory_order_relaxed) << ",\n"
         << "  \"computedMaterialViewFallback\": " << std::quoted(computedMaterialViewFallback_) << ",\n"
         << "  \"conservativeOcclusionPrepared\": " << (conservativeFrames_[currentFrame_].ticket?"true":"false") << ",\n"
         << "  \"mainDepthSplitRecorded\": " << (mainDepthSplitRecorded_[currentFrame_]?"true":"false") << ",\n"
         << "  \"conservativeOcclusionCommands\": " << (conservativeFrames_[currentFrame_].ticket?conservativeFrames_[currentFrame_].ticket->count:0) << ",\n"
         << "  \"conservativeOcclusionLastZeroCommands\": " << conservativeFrames_[currentFrame_].lastZeroCommands << ",\n"
         << "  \"conservativeOcclusionFallback\": " << std::quoted(conservativeFallback_) << ",\n"
         << "  \"staticSkinningReusedInstances\": " << (computeSkinningEnabled_?staticSkinningOutputs_.at(currentFrame_).reusedCount():0) << ",\n"
         << "  \"staticSkinningReusedVertices\": " << (computeSkinningEnabled_?staticSkinningOutputs_.at(currentFrame_).reusedVertexCount():0) << ",\n"
         << "  \"motionPreviousValidObjects\": " << motionPreviousValidObjects_ << ",\n"
         << "  \"motionOutputActive\": " << (motionPass_?"true":"false") << ",\n"
         << "  \"motionDescriptorWrites\": " << (motionPass_?motionPass_->descriptorWriteCount():0) << ",\n"
         << "  \"motionDescriptorReuses\": " << (motionPass_?motionPass_->descriptorReuseCount():0) << ",\n"
         << "  \"temporalMaterialSamples\": " << (temporalMaterialSamplesActive()?"true":"false") << ",\n"
         << "  \"reflectionSurfaceSnapshot\": " << (reflectionSurfaceFormat_==VK_FORMAT_R32G32B32A32_SFLOAT?"true":"false") << ",\n"
         << "  \"screenReflectionComputePrepared\": " << (screenReflectionPrepared()?"true":"false") << ",\n"
         << "  \"screenReflectionAlgorithmRequested\": " << std::quoted(screenSpaceReflectionAlgorithmName(reflectionSettings_[currentFrame_].algorithm)) << ",\n"
         << "  \"screenReflectionAlgorithm\": " << std::quoted(reflectionShadingActive_[currentFrame_]?(reflectionActive_[currentFrame_]&&projectedReflections_?"projected":"linear"):"disabled") << ",\n"
         << "  \"screenReflectionProducer\": " << std::quoted(screenReflectionProducer(static_cast<unsigned>(currentFrame_))) << ",\n"
         << "  \"screenReflectionFallback\": " << nlohmann::json(screenReflectionFallback(static_cast<unsigned>(currentFrame_))).dump() << ",\n"
         << "  \"screenReflectionComputeActive\": " << (reflectionActive_[currentFrame_]?"true":"false") << ",\n"
         << "  \"screenReflectionTemporalPrepared\": " << (screenReflectionTemporalPrepared()?"true":"false") << ",\n"
         << "  \"screenReflectionTemporalActive\": " << (screenReflectionTemporalPrepared()&&reflectionActive_[currentFrame_]?"true":"false") << ",\n"
         << "  \"screenReflectionTemporalPreparation\": " << std::quoted(reflectionHistoryPreparation_) << ",\n"
         << "  \"screenReflectionHistoryValid\": " << (reflectionHistoryValid_[currentFrame_]?"true":"false") << ",\n"
         << "  \"screenReflectionHistorySubmission\": " << reflectionHistorySubmission_ << ",\n"
         << "  \"screenReflectionHistoryInputSubmission\": " << reflectionInputSubmissions_[currentFrame_] << ",\n"
         << "  \"screenReflectionMotionUvOffset\": " << nlohmann::json(reflectionMotionUvOffsets_[currentFrame_]).dump() << ",\n"
         << "  \"screenReflectionOwnsMotion\": " << (reflectionOwnedMotion_?"true":"false") << ",\n"
         << "  \"screenReflectionMotionBytes\": " << (screenReflectionTemporalPrepared()&&motionTarget_?motionTarget_->byteSize():0) << ",\n"
         << "  \"screenReflectionReprojectionBytes\": " << (reflectionReprojection_?reflectionReprojection_->byteSize():0) << ",\n"
         << "  \"screenReflectionPreparation\": " << std::quoted(reflectionPreparation_) << ",\n"
         << "  \"screenReflectionLevels\": " << (projectedReflections_?projectedReflections_->levels():screenReflections_?screenReflections_->levels():0) << ",\n"
         << "  \"screenReflectionWidth\": " << (screenReflectionPrepared()?screenReflectionOutput(0).extent.width:0) << ",\n"
         << "  \"screenReflectionHeight\": " << (screenReflectionPrepared()?screenReflectionOutput(0).extent.height:0) << ",\n"
         << "  \"screenReflectionImageBudgetBytes\": " << (projectedReflections_?projectedReflections_->imageByteBudget():screenReflections_?screenReflections_->imageByteBudget():0) << ",\n"
         << "  \"ordinaryOpaquePipelineCount\": " << std::count_if(ordinaryOpaquePipelines_.begin(),ordinaryOpaquePipelines_.end(),[](auto p){return p!=VK_NULL_HANDLE;}) << ",\n"
         << "  \"materialClassPipelineCount\": " << [&]{unsigned count=0;for(const auto& variants:materialClassPipelines_)for(auto p:variants)count+=p!=VK_NULL_HANDLE;return count;}() << ",\n"
         << "  \"materialClassFeatureSpecializations\": " << [&]{
             auto policies=nlohmann::json::array();
             for(unsigned index=0;index<materialClassPipelines_.size();++index)
                 if(std::any_of(materialClassPipelines_[index].begin(),materialClassPipelines_[index].end(),[](auto p){return p!=VK_NULL_HANDLE;})){
                     const auto& policy=materialClassFeatureSpecializations_[index];
                     policies.push_back({{"class",index},{"fixedMask",policy.fixedMask},{"fixedValue",policy.fixedValue}});
                 }
             return policies.dump();
         }() << ",\n"
         << "  \"ordinaryOpaqueSnapshotPipelineCount\": " << std::count_if(ordinaryOpaqueSnapshotPipelines_.begin(),ordinaryOpaqueSnapshotPipelines_.end(),[](auto p){return p!=VK_NULL_HANDLE;}) << ",\n"
         << "  \"irradianceResourceKind\": " << std::quoted(irradianceClipmapActive_?"clipmap":!irradianceVariants_.empty()?"grid-variants":irradianceVolume_.cells.empty()?"none":"grid") << ",\n"
         << "  \"irradianceQueryScope\": \"physical-surface\",\n"
         << "  \"irradianceQuery\": {\"normalOffset\":" << std::setprecision(std::numeric_limits<float>::max_digits10) << scene_.irradianceVolume.sampling.normalOffset
         << ",\"jitterAmplitude\":" << scene_.irradianceVolume.sampling.jitterAmplitude
         << ",\"phase\":" << scene_.irradianceVolume.sampling.phase
         << ",\"pixelOrigin\":" << std::quoted(scene_.irradianceVolume.sampling.pixelOrigin==IrradianceQueryParameters::PixelOrigin::TopLeft?"top-left":"bottom-left")
         << ",\"jitterSpace\":" << std::quoted(scene_.irradianceVolume.sampling.jitterSpace==IrradianceQueryParameters::JitterSpace::World?"world":"field")
         << "},\n" << std::setprecision(reportPrecision)
         << "  \"pixelIntegralPipelineCount\": " << (std::count_if(hairIntegralPipelines_.begin(),hairIntegralPipelines_.end(),[](auto p){return p!=VK_NULL_HANDLE;})+std::count_if(hairIntegralSnapshotPipelines_.begin(),hairIntegralSnapshotPipelines_.end(),[](auto p){return p!=VK_NULL_HANDLE;})) << ",\n"
         << "  \"temporalSamplingPattern\": " << std::quoted(kTemporalSamplingPattern) << ",\n"
         << "  \"motionResponseEncoding\": \"coverage-reactivity-v3\",\n"
         << "  \"temporalViewSubmission\": " << temporalView_.lastSubmission() << ",\n"
         << "  \"temporalCameraStateValid\": " << (temporalView_.committed()?"true":"false") << ",\n"
         << "  \"temporalViewSampleIndex\": " << (temporalView_.committed()?temporalView_.committed()->sampleIndex:0) << ",\n"
         << "  \"materialSurfaceProfileLayoutVersion\": " << PackedMaterialSurfaceProfile::kLayoutVersion << ",\n"
         << "  \"materialCoverageSources\": " << [&] {
             nlohmann::json values=nlohmann::json::array();
             const auto append=[&](const LoadedAsset& mesh,std::size_t base) {
                 for(std::size_t index=0;index<mesh.materials.size();++index) {
                     const auto& material=mesh.materials[index];if(!material.coverageTexture.present)continue;
                     values.push_back({{"materialIndex",base+index},{"name",material.name},
                         {"channel",material.coverageTexture.channel==AssetMaterial::CoverageTexture::Channel::Red?"red":"alpha"},
                         {"lodPolicy",material.coverageTexture.lodPolicy==AssetMaterial::CoverageTexture::LodPolicy::EllipseMajor?"ellipse-major":"device"},
                         {"width",material.metallicRoughnessWidth},{"height",material.metallicRoughnessHeight},
                         {"authoredMipLevels",material.authoredMipLevels[2]},{"sampler",material.textureSettings[2].describe()}});
                 }
             };
             append(asset_,0);for(const auto& resource:additionalResources_)append(resource->asset,resource->globalMaterialBase);
             return values.dump();
         }() << ",\n"
         << "  \"nprRampCompositions\": " << [&] {
             nlohmann::json values=nlohmann::json::array();
             const auto append=[&](const LoadedAsset& mesh,std::size_t base) {
                 for(std::size_t index=0;index<mesh.materials.size();++index) {
                     const auto& material=mesh.materials[index];
                     if(!material.nprDiffuse.present||material.nprDiffuse.rampComposition==NprRampComposition::MaskVisibility)continue;
                     values.push_back({{"materialIndex",base+index},{"name",material.name},{"rampComposition",
                         material.nprDiffuse.rampComposition==NprRampComposition::ViewFacingMask?"view-facing-mask":"view-ramp-alpha"}});
                 }
             };
             append(asset_,0);for(const auto& resource:additionalResources_)append(resource->asset,resource->globalMaterialBase);
             return values.dump();
         }() << ",\n"
         << "  \"materialLightingReceivers\": " << [&] {
             nlohmann::json values=nlohmann::json::array();
             const auto append=[&](const LoadedAsset& mesh,std::size_t base) {
                 for(std::size_t index=0;index<mesh.materials.size();++index) {
                     const auto& material=mesh.materials[index];
                     const auto flags=materialEnvironmentFlags(material.environmentLighting);
                     if(flags==0&&material.mainLightShadow==MaterialMainLightShadow::Scene)continue;
                     nlohmann::json value={{"materialIndex",base+index},{"name",material.name},
                         {"diffuse",flags&1?"global-environment":"scene"},
                         {"reflection",flags&2?"global-environment":"scene"},
                         {"specularModel",material.environmentLighting.fittedSpecular?"ggx-multiscatter-fit":"scene"},
                         {"mainLightShadow",material.mainLightShadow==MaterialMainLightShadow::ObjectShadow?"object-shadow":"scene"},
                         {"globalIntensity",nullptr}};
                     if(material.environmentLighting.reflectionLayer)value["reflectionLayer"]=*material.environmentLighting.reflectionLayer;
                     if(material.environmentLighting.globalIntensity)value["globalIntensity"]=*material.environmentLighting.globalIntensity;
                     values.push_back(std::move(value));
                 }
             };
             append(asset_,0);for(const auto& resource:additionalResources_)append(resource->asset,resource->globalMaterialBase);
             return values.dump();
         }() << ",\n"
         << "  \"materialDisplayTransforms\": " << [&] {
             nlohmann::json values=nlohmann::json::array();
             const auto append=[&](const LoadedAsset& mesh,std::size_t base) {
                 for(std::size_t index=0;index<mesh.materials.size();++index) {
                     const auto& material=mesh.materials[index];
                     if(material.displayTransform!=MaterialDisplayTransform::Scene)
                         values.push_back({{"materialIndex",base+index},{"name",material.name},
                             {"displayTransform",materialDisplayTransformName(material.displayTransform)}});
                 }
             };
             append(asset_,0);for(const auto& resource:additionalResources_)append(resource->asset,resource->globalMaterialBase);
             return values.dump();
         }() << ",\n"
         << "  \"materialRadianceScales\": " << [&] {
             nlohmann::json values=nlohmann::json::array();
             const auto append=[&](const LoadedAsset& mesh,std::size_t base) {
                 for(std::size_t index=0;index<mesh.materials.size();++index) {
                     const auto& material=mesh.materials[index];
                     if(material.radianceScale!=1)
                         values.push_back({{"materialIndex",base+index},{"name",material.name},{"radianceScale",material.radianceScale}});
                 }
             };
             append(asset_,0);
             for(const auto& resource:additionalResources_)append(resource->asset,resource->globalMaterialBase);
             return values.dump();
         }() << ",\n"
         << "  \"outlineProjectionLayoutVersion\": " << PackedOutlineProjectionRecord::kLayoutVersion << ",\n"
         << "  \"snapshotRasterizationSamples\": " << (snapshotMultisampling_?4:1) << ",\n"
         << "  \"snapshotMultisampleBytes\": " << (snapshotMultisampling_?snapshotMultisampling_->byteSize():0) << ",\n"
         << "  \"snapshotMultisampleAllocatedBytes\": " << (snapshotMultisampling_?snapshotMultisampling_->allocatedByteSize():0) << ",\n"
         << "  \"outlineMaskSamples\": " << rasterizationSamples_ << ",\n"
         << "  \"outlineProjectionBytes\": " << (outlineProjection_?outlineProjection_->buffer().size:0) << ",\n"
         << "  \"outlineProjectionMaterials\": " << (outlineProjection_?outlineProjection_->recordCount():0) << ",\n"
         << "  \"outlineProjectionCoordinates\": " << (outlineProjection_?outlineProjection_->coordinateCount():0) << ",\n"
         << "  \"instanceDataLayoutVersion\": " << SceneInstanceGpuData::kLayoutVersion << ",\n"
         << "  \"cascadeProjectionLayoutVersion\": 2,\n"
         << "  \"cascadeCasterDistance\": " << renderSettings_->shadowDistance << ",\n"
         << "  \"cameraUniformBytes\": " << sizeof(UniformBufferObject) << ",\n"
         << "  \"referenceCameraPrograms\": " << (referenceCameraPrepared_?"true":"false") << ",\n"
         << "  \"referenceCameraEnabled\": " << (referenceCamera_?"true":"false") << ",\n"
         << "  \"referenceCameraLayoutVersion\": 1,\n"
         << "  \"referenceCameraConservativeRetention\": " << (referenceCamera_&&(referenceProjectedSurface_||renderSettings_->outline.silhouetteWidthPixels>0)?"true":"false") << ",\n"
         << "  \"unlitFrameLayoutVersion\": 1,\n"
         << "  \"viewFogEnabled\": " << (viewFog_?"true":"false") << ",\n"
         << "  \"viewFogAnalyticEnabled\": " << (viewFog_&&scene_.viewFog.analytic?"true":"false") << ",\n"
         << "  \"viewFogGeneratedHeightEnabled\": " << (viewFog_&&scene_.viewFog.generatedHeightVolume?"true":"false") << ",\n"
         << "  \"viewFogGeneratedHeightDimensions\": " << (viewFog_&&scene_.viewFog.generatedHeightVolume
             ?nlohmann::json(scene_.viewFog.generatedHeightVolume->dimensions).dump():"null") << ",\n"
         << "  \"viewFogGeneratedHeightFarViewDepth\": " << (viewFog_&&scene_.viewFog.generatedHeightVolume
             ?nlohmann::json(scene_.viewFog.generatedHeightVolume->farViewDepth).dump():"null") << ",\n"
         << "  \"viewFogFrameBytes\": " << sizeof(PackedViewFogFrame) << ",\n"
         << "  \"viewFogMatch\": \"" << fogViewMatchName(viewFog_?viewFog_->match:FogViewMatch::Disabled) << "\",\n"
         << "  \"viewFogFrameLayoutVersion\": " << PackedViewFogFrame::layoutVersion << ",\n"
         << "  \"objectShadowLayoutVersion\": " << ObjectShadowGpuHeader::kLayoutVersion << ",\n"
         << "  \"objectShadowPrepared\": " << (objectShadowPrepared_?"true":"false") << ",\n"
         << "  \"objectShadowExactDepthBias\": " << (objectShadowPrepared_&&rhi_->supportsExactDepthBias()?"true":"false") << ",\n"
         << "  \"objectShadowPages\": " << (instanceSnapshot_?instanceSnapshot_->objectShadowPages.size():0) << ",\n"
         << "  \"objectShadowDepthBytes\": " << (objectShadowAtlas_&&objectShadowAtlas_->image().image?ObjectShadowAtlas::kDepthBytes:0) << ",\n"
         << "  \"materialTextureBindingLayoutVersion\": " << kTextureBindingLayoutVersion << ",\n"
         << "  \"sharedMaterialTextureSlots\": " << kSharedTextureSlots << ",\n"
         << "  \"lightBufferLayoutVersion\": " << RenderLightGpu::kLayoutVersion << ",\n"
         << "  \"faceSdfTextures\": " << faceSdfTextureCount_ << ",\n"
         << "  \"showcasePlatformPrepared\": " << (platformPrepared_?"true":"false") << ",\n"
         << "  \"sceneTriangles\": " << triangles << ",\n"
         << "  \"skinnedVertices\": " << skinned << ",\n"
         << "  \"transparentTriangles\": " << transparent << ",\n"
         << "  \"jointCapacity\": " << jointCapacity_ << ",\n"
         << "  \"vertexCapacity\": " << vertexCapacity_ << ",\n";
    const auto textureStats=materialTextureCache_?materialTextureCache_->statistics():SampledTextureCacheStatistics{};
    const auto payloadStats=materialPixelPool_?materialPixelPool_->statistics():ImmutableBytePoolStatistics{};
    json << "  \"materialPixelPayloads\": {\"livePayloads\": " << payloadStats.livePayloads
         << ", \"decodedBytes\": " << payloadStats.decodedBytes << ", \"storedBytes\": " << payloadStats.storedBytes << "},\n";
    auto sourcePixelBytes=materialSourcePixelBytes(asset_);
    for(const auto& resource:additionalResources_)sourcePixelBytes+=materialSourcePixelBytes(resource->asset);
    json << "  \"materialTextureCache\": {\"requests\": " << textureStats.requests
         << ", \"hits\": " << textureStats.hits << ", \"uniqueTextures\": " << textureStats.uniqueTextures
         << ", \"requestedBytes\": " << textureStats.requestedBytes << ", \"residentBytes\": " << textureStats.residentBytes
         << ", \"retainedPixelBytes\": " << textureStats.retainedPixelBytes
         << ", \"releasedIdentityBytes\": " << textureStats.releasedIdentityBytes
         << ", \"referencedPixelBytes\": " << textureStats.referencedPixelBytes
         << ", \"retainedIdentityStorageBytes\": " << textureStats.retainedIdentityStorageBytes
         << ", \"releasedIdentityStorageBytes\": " << textureStats.releasedIdentityStorageBytes
         << ", \"channelSavedBytes\": " << textureStats.channelSavedBytes
         << ", \"compactedTextures\": " << textureStats.compactedTextures
         << ", \"sealed\": " << (materialTextureCache_&&materialTextureCache_->sealed()?"true":"false")
         << ", \"hashedPixelBytes\": " << textureStats.hashedPixelBytes << ", \"copiedPixelBytes\": " << textureStats.copiedPixelBytes
         << ", \"transferredPixelBytes\": " << textureStats.transferredPixelBytes << ", \"discardedPixelBytes\": " << textureStats.discardedPixelBytes
         << ", \"hashMs\": " << textureStats.hashMs << ", \"matchMs\": " << textureStats.matchMs
         << ", \"mipMs\": " << textureStats.mipMs << ", \"uploadMs\": " << textureStats.uploadMs << "},\n";
    json << "  \"sceneLoad\": {\"cpuPrepareMs\": " << loadTimings_.cpuPrepareMs
         << ", \"meshUploadMs\": " << loadTimings_.meshUploadMs << ", \"materialUploadMs\": " << loadTimings_.materialUploadMs
         << ", \"sharedTexturesMs\": " << loadTimings_.sharedTexturesMs << ", \"buffersMs\": " << loadTimings_.buffersMs
         << ", \"skinningMs\": " << loadTimings_.skinningMs << ", \"descriptorsMs\": " << loadTimings_.descriptorsMs
         << ", \"pipelinesMs\": " << loadTimings_.pipelinesMs << ", \"decodedMaterialPixelBytes\": " << decodedMaterialPixelBytes_
         << ", \"remainingMaterialPixelBytes\": " << sourcePixelBytes << "},\n";
    json << "  \"animationIndex\": " << animationIndex_ << ",\n"
         << "  \"animation\": " << std::quoted(animationName) << ",\n";
}

void CharacterSceneRenderer::onAnimationKey(
    const int key,
    const int action) {
    if (action != GLFW_PRESS) {
        return;
    }
    if (key == GLFW_KEY_F4) {
        animationPlaying_ = !animationPlaying_;
    } else if (key == GLFW_KEY_F11) {
        animationTime_ = 0.0F;
        animationPlaying_ = true;
    } else if (key == GLFW_KEY_7 || key == GLFW_KEY_8) {
        if (asset_.animations.empty()) {
            return;
        }
        const std::size_t count = asset_.animations.size();
        animationIndex_ = key == GLFW_KEY_7
            ? (animationIndex_ + count - 1) % count
            : (animationIndex_ + 1) % count;
        animationTime_ = 0.0F;
    } else if (key == GLFW_KEY_9) {
        const std::string& animationName = asset_.animations.empty()
            ? "none"
            : asset_.animations[animationIndex_].name;
        azurerender::RuntimeDiagnostics::instance().print(
            "input",
            "Animation: " + animationName + " index "
                + std::to_string(animationIndex_) + " time "
                + std::to_string(animationTime_) + "s "
                + (animationPlaying_ ? "playing" : "paused"));
    }
}

// ---------------------------------------------------------------------------
// Resource creation
// ---------------------------------------------------------------------------

void CharacterSceneRenderer::createMeshBuffers(
    LoadedAsset& asset,
    rhi::GpuBuffer& vertexBuffer,
    rhi::GpuBuffer& indexBuffer,rhi::GpuBuffer& vertexColorBuffer) {
    if(vertexBuffer.buffer||indexBuffer.buffer||vertexColorBuffer.buffer)
        throw std::logic_error("Retire mesh buffers before creating their replacement");
    if(!asset.vertexColors.empty()&&asset.vertexColors.size()!=asset.vertices.size())
        throw std::invalid_argument("Vertex color stream must match the mesh vertex count");
    const auto upload=[&](const void* data,VkDeviceSize size,VkBufferUsageFlags usage){
        rhi::GpuBuffer staging{},target{};
        try {
            staging=allocator_->createBuffer(size,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,true);
            if(!staging.mapped)throw std::runtime_error("Vertex upload requires mapped staging memory");
            std::memcpy(staging.mapped,data,static_cast<std::size_t>(size));
            target=allocator_->createBuffer(size,VK_BUFFER_USAGE_TRANSFER_DST_BIT|usage,false);
            rhi_->copyBuffer(staging,target,size);allocator_->destroyBuffer(staging);return target;
        }catch(...){allocator_->destroyBuffer(staging);allocator_->destroyBuffer(target);throw;}
    };
    if(!whiteVertexColorBuffer_.buffer){const std::array<float,4> white{1,1,1,1};
        whiteVertexColorBuffer_=upload(white.data(),sizeof(white),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);}
    try {
        vertexBuffer=upload(asset.vertices.data(),sizeof(AssetVertex)*asset.vertices.size(),
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        indexBuffer=upload(asset.indices.data(),sizeof(std::uint32_t)*asset.indices.size(),VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        if(!asset.vertexColors.empty())vertexColorBuffer=upload(asset.vertexColors.data(),
            sizeof(std::array<float,4>)*asset.vertexColors.size(),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }catch(...){allocator_->destroyBuffer(vertexBuffer);allocator_->destroyBuffer(indexBuffer);allocator_->destroyBuffer(vertexColorBuffer);throw;}
}

void CharacterSceneRenderer::createVertexBuffer() {
    createMeshBuffers(asset_, vertexBuffer_, indexBuffer_,vertexColorBuffer_);
}

void CharacterSceneRenderer::createIndexBuffer() {
}

template <typename Pixels>
void CharacterSceneRenderer::uploadTextureData(
    const Pixels& pixels,
    const std::uint32_t width,
    const std::uint32_t height,
    const VkFormat format,
    const bool clampVertical,
    GpuTexture& texture,
    const std::uint32_t requestedMipLevels,TextureFilterSemantic semantic,float alphaCutoff,const TextureImportSettings* importSettings) {
    std::vector<std::uint8_t> filtered;unsigned mipLevels=requestedMipLevels;
    if(!rhi_->supportsSampledImage(format,!importSettings||importSettings->filter=="linear"))throw std::runtime_error("Device does not support the decoded texture sampling format");
    if constexpr(sizeof(typename std::decay_t<Pixels>::value_type)==1){
        const auto baseBytes=std::size_t(width)*height*4;
        if(requestedMipLevels>1&&pixels.size()>baseBytes){
            std::size_t expected=0;unsigned w=width,h=height;for(unsigned level=0;level<requestedMipLevels;++level){expected+=std::size_t(w)*h*4;w=std::max(w/2,1U);h=std::max(h/2,1U);}
            if(pixels.size()!=expected)throw std::invalid_argument("Authored texture mip storage is invalid");filtered.assign(pixels.begin(),pixels.end());
        }else if(requestedMipLevels==1&&pixels.size()>baseBytes)filtered.assign(pixels.begin(),pixels.begin()+baseBytes);
        else if(requestedMipLevels==0){auto chain=buildTextureMipChain(pixels,width,height,semantic,alphaCutoff,!importSettings||importSettings->filter=="linear");filtered=std::move(chain.pixels);mipLevels=chain.levels;}
    }
    bool authoredHalfMips=false;
    if constexpr(sizeof(typename std::decay_t<Pixels>::value_type)==2) {
        if(requestedMipLevels>1&&pixels.size()>std::size_t(width)*height*4) {
            std::size_t expected=0;unsigned w=width,h=height;
            for(unsigned level=0;level<requestedMipLevels;++level){expected+=std::size_t(w)*h*4;w=std::max(w/2,1U);h=std::max(h/2,1U);}
            if(pixels.size()!=expected)throw std::invalid_argument("Authored HDR mip storage is invalid");
            authoredHalfMips=true;
        }
    }
    const bool cpuMips=!filtered.empty();
    const bool suppliedMips=cpuMips||authoredHalfMips;
    const VkDeviceSize size = static_cast<VkDeviceSize>(cpuMips?filtered.size():pixels.size())
        * sizeof(typename std::decay_t<Pixels>::value_type);
    rhi::GpuBuffer staging = allocator_->createBuffer(
        size,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        true);
    std::memcpy(
        staging.mapped, cpuMips?static_cast<const void*>(filtered.data()):static_cast<const void*>(pixels.data()), static_cast<std::size_t>(size));
    texture.image = allocator_->createImage2D(
        width,
        height,
        format,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
            | (mipLevels > 1 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0)
            | (computeIblEnabled_
                   && mipLevels > 1
                   && format == VK_FORMAT_R16G16B16A16_SFLOAT
                ? VK_IMAGE_USAGE_STORAGE_BIT
                : 0),
        mipLevels);
    rhi_->transitionImageLayout(
        texture.image,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        mipLevels);
    rhi_->copyBufferToImage(staging, texture.image, width, height,suppliedMips?mipLevels:1,4*sizeof(typename std::decay_t<Pixels>::value_type));
    if (mipLevels > 1 && !suppliedMips) {
        rhi_->generateMipmaps(texture.image, format, width, height, mipLevels);
    } else {
        rhi_->transitionImageLayout(
            texture.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            mipLevels);
    }
    allocator_->destroyBuffer(staging);
    texture.view = rhi_->createImageView(
        texture.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels);
    rhi::SamplerDesc samplerDesc{};
    samplerDesc.addressU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.addressV = clampVertical
        ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
        : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.addressW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerDesc.maxLod = static_cast<float>(mipLevels - 1);
    samplerDesc.maxAnisotropy = clampVertical?1.0F:8.0F;
    if(importSettings)samplerDesc=importSettings->sampler(mipLevels,16);
    texture.sampler = rhi_->createSampler(samplerDesc);
}

void CharacterSceneRenderer::uploadMaterialTextures(LoadedAsset& asset,std::vector<GpuMaterial>& gpuMaterials){
    gpuMaterials.resize(asset.materials.size());
    for(std::size_t index=0;index<asset.materials.size();++index)for(unsigned slot=0;slot<kMaterialTextureSlots;++slot)uploadMaterialTexture(asset,gpuMaterials,index,slot);
}
void CharacterSceneRenderer::uploadMaterialTexture(LoadedAsset& asset,std::vector<GpuMaterial>& materials,std::size_t index,unsigned slot){
    auto& m=asset.materials.at(index);auto& g=materials.at(index);
    const auto& settings=m.textureSettings.at(slot);
    const auto mipLevels=settings.mipPolicy=="none"?1U:m.authoredMipLevels.at(slot);
    const auto colorFormat=settings.colorSpace=="srgb"?VK_FORMAT_R8G8B8A8_SRGB:VK_FORMAT_R8G8B8A8_UNORM;
    using PixelKind=AssetMaterial::PixelKind;
    const auto upload=[&](PixelKind kind,unsigned width,unsigned height,
                         SampledTextureBinding& binding,unsigned levels,float cutoff=0) {
        auto& pixels=materialPixelBytes(m,kind);auto& prepared=m.preparedPixels.at(static_cast<std::size_t>(kind));
        if(!materialTextureCache_)throw std::logic_error("Material texture cache is not initialized");
        SampledTextureUpload request;request.width=width;request.height=height;request.format=colorFormat;
        request.mipLevels=levels;request.semantic=settings.semantic();request.alphaCutoff=cutoff;
        request.sampler=settings.sampler(1,16);request.sampler.maxLod=VK_LOD_CLAMP_NONE;
        if(slot==4&&m.faceSdf.authoredMaskMip) {
            // Keep filtered mask reads on the original base-level sampler.
            // The face geometry calculation fetches authored levels directly.
            auto fixedLookup=azurerender::TextureImportSettings{};
            fixedLookup.wrapU=fixedLookup.wrapV="clamp";
            request.sampler=fixedLookup.sampler(1,16);
        }
        const auto bytes=materialPixelLogicalBytes(m,kind);
        if(bytes>=16U*1024U*1024U)RuntimeDiagnostics::instance().info("render",
            "Scene material texture begin: "+m.name+", slot="+std::to_string(slot)+", bytes="+std::to_string(bytes));
        if(prepared){binding=materialTextureCache_->acquirePrepared(prepared,request);prepared.reset();}
        else binding=materialTextureCache_->acquire(std::move(pixels),request);
    };
    switch(slot){
    case 0:upload(PixelKind::BaseColor,m.baseColorWidth,m.baseColorHeight,g.baseColor,mipLevels,
        m.alphaMode==AssetAlphaMode::Mask&&!m.coverageTexture.present?m.alphaCutoff:0);break;
    case 1:upload(PixelKind::Normal,m.normalWidth,m.normalHeight,g.normal,mipLevels);break;
    case 2:upload(PixelKind::MetallicRoughness,m.metallicRoughnessWidth,m.metallicRoughnessHeight,g.metallicRoughness,mipLevels,
        m.coverageTexture.present?m.alphaCutoff:0);break;
    case 3:upload(PixelKind::SpecularEmissive,m.specularEmissiveWidth,m.specularEmissiveHeight,g.specularEmissive,mipLevels);break;
    case 4:upload(PixelKind::StyleMask,m.styleMaskWidth,m.styleMaskHeight,g.styleMask,mipLevels);break;
    case 5:upload(PixelKind::Matcap,m.matcapWidth,m.matcapHeight,g.matcap,mipLevels);break;
    case 6:upload(PixelKind::HairData,m.hairDataWidth,m.hairDataHeight,g.hairData,mipLevels);break;
    case 7:{if(m.projectedHairRamp.present){auto& h=m.projectedHairRamp;upload(PixelKind::ProjectedParameters,h.parameterWidth,h.parameterHeight,g.faceSdf,mipLevels);}
        else if(faceSdfPrepared_&&m.faceSdf.present){upload(PixelKind::FaceSdf,m.faceSdf.width,m.faceSdf.height,g.faceSdf,mipLevels);++faceSdfTextureCount_;}break;}
    case 8:if(m.projectedHairRamp.line.present){auto& line=m.projectedHairRamp.line;upload(PixelKind::ProjectedLine,line.width,line.height,g.shadowColorLut,mipLevels);}
        else upload(PixelKind::ShadowColorLut,m.shadowColorLutWidth,m.shadowColorLutHeight,g.shadowColorLut,
            m.unlitTextureLayers.coverageLayer.present?mipLevels:1);break;
    default:throw std::runtime_error("Invalid material upload slot");
    }
}

void CharacterSceneRenderer::createTexture(bool uploadMaterials) {

    const auto loadPpmTexture = [](const std::string& path) {
        std::ifstream stream(std::filesystem::u8path(path));
        if (!stream) {
            throw std::runtime_error("Could not open toon-ramp atlas: " + path);
        }
        std::string magic;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t maximum = 0;
        stream >> magic >> width >> height >> maximum;
        if (magic != "P3" || width < 8 || height != 10 || maximum != 255) {
            throw std::runtime_error("Invalid P3 toon-ramp atlas: " + path);
        }
        std::vector<std::uint8_t> pixels(
            static_cast<std::size_t>(width) * height * 4);
        for (std::size_t pixel = 0; pixel < pixels.size() / 4; ++pixel) {
            std::uint32_t red = 0;
            std::uint32_t green = 0;
            std::uint32_t blue = 0;
            if (!(stream >> red >> green >> blue)
                || red > maximum || green > maximum || blue > maximum) {
                throw std::runtime_error("Invalid toon-ramp pixel data: " + path);
            }
            pixels[pixel * 4 + 0] = static_cast<std::uint8_t>(red);
            pixels[pixel * 4 + 1] = static_cast<std::uint8_t>(green);
            pixels[pixel * 4 + 2] = static_cast<std::uint8_t>(blue);
            pixels[pixel * 4 + 3] = 255;
        }
        std::string trailing;
        if (stream >> trailing) {
            throw std::runtime_error("Unexpected trailing toon-ramp data: " + path);
        }
        struct LoadedPpm {
            std::vector<std::uint8_t> pixels;
            std::uint32_t width;
            std::uint32_t height;
        };
        return LoadedPpm{std::move(pixels), width, height};
    };

    if(uploadMaterials)uploadMaterialTextures(asset_, gpuMaterials_);

    constexpr std::uint32_t kEnvironmentWidth = 512;
    constexpr std::uint32_t kEnvironmentHeight = 256;
    constexpr float kPi = 3.14159265358979323846F;
    std::vector<std::uint16_t> environmentPixels;
    std::uint32_t environmentWidth = kEnvironmentWidth;
    std::uint32_t environmentHeight = kEnvironmentHeight;
    std::uint32_t authoredEnvironmentMips = 0;
    if (!environmentSource_.path.empty()) {
        const EnvironmentImage environment =
            loadEnvironmentImage(environmentSource_);
        if(environment.projection==EnvironmentProjection::CubeFaces)
            throw std::invalid_argument("Global environment requires an equirectangular source");
        environmentPixels = environment.rgba16f;
        environmentWidth = environment.width;
        environmentHeight = environment.height;
        authoredEnvironmentMips = environment.authoredMipLevels;
        azurerender::RuntimeDiagnostics::instance().print(
            "asset",
            "Environment: " + environment.description + " ("
                + std::to_string(environmentWidth) + "x"
                + std::to_string(environmentHeight) + ")");
    } else {
        environmentPixels.resize(
            static_cast<std::size_t>(kEnvironmentWidth)
            * kEnvironmentHeight
            * 4);
        environmentWidth = kEnvironmentWidth;
        environmentHeight = kEnvironmentHeight;
        const Vector3 sunDirection = {0.45F, 0.85F, 0.35F};
        const float sunLength = std::sqrt(dot(sunDirection, sunDirection));
        const Vector3 normalizedSun = {
            sunDirection[0] / sunLength,
            sunDirection[1] / sunLength,
            sunDirection[2] / sunLength,
        };
        for (std::uint32_t y = 0; y < kEnvironmentHeight; ++y) {
            const float v =
                (static_cast<float>(y) + 0.5F)
                / static_cast<float>(kEnvironmentHeight);
            const float theta = v * kPi;
            const float directionY = std::cos(theta);
            const float ringRadius = std::sin(theta);
            for (std::uint32_t x = 0; x < kEnvironmentWidth; ++x) {
                const float u =
                    (static_cast<float>(x) + 0.5F)
                    / static_cast<float>(kEnvironmentWidth);
                const float phi = (u - 0.5F) * 2.0F * kPi;
                const Vector3 direction = {
                    ringRadius * std::cos(phi),
                    directionY,
                    ringRadius * std::sin(phi),
                };
                const float skyAmount =
                    std::clamp(directionY * 0.5F + 0.5F, 0.0F, 1.0F);
                const float horizon = std::exp(-std::abs(directionY) * 9.0F);
                const float sun = std::pow(
                    std::max(dot(direction, normalizedSun), 0.0F),
                    320.0F);
                const std::array<float, 3> ground = {0.055F, 0.075F, 0.090F};
                const std::array<float, 3> zenith = {0.20F, 0.34F, 0.46F};
                const std::array<float, 3> horizonColor = {0.38F, 0.43F, 0.46F};
                const float sunIntensity = 24.0F * sun;
                const std::size_t pixel =
                    (static_cast<std::size_t>(y) * kEnvironmentWidth + x) * 4;
                for (std::size_t channel = 0; channel < 3; ++channel) {
                    float color =
                        ground[channel] * (1.0F - skyAmount)
                        + zenith[channel] * skyAmount;
                    color = color * (1.0F - horizon * 0.55F)
                        + horizonColor[channel] * horizon * 0.55F;
                    color += sunIntensity * (channel == 2 ? 0.70F : 1.0F);
                    environmentPixels[pixel + channel] =
                        environmentFloatToHalf(std::clamp(color, 0.0F, 32.0F));
                }
                environmentPixels[pixel + 3] = environmentFloatToHalf(1.0F);
            }
        }
    }
    uploadTextureData(
        environmentPixels,
        environmentWidth,
        environmentHeight,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        true,
        environmentTexture_,
        authoredEnvironmentMips ? authoredEnvironmentMips : kEnvironmentMipLevels);
    if (authoredEnvironmentMips) {
        azurerender::RuntimeDiagnostics::instance().info("render", "Environment: preserved authored HDR mip chain; runtime prefilter skipped");
    } else if (computeIblEnabled_) {
        createEnvironmentPrefilter();
    } else {
        azurerender::RuntimeDiagnostics::instance().info(
            "render", "Character IBL: hardware mip fallback path");
    }

    scene_.reflectionProbe.validate();
    if(probeFieldActive_){
        const auto fieldAsset=OctahedralEnvironment::load(std::filesystem::u8path(scene_.reflectionProbe.texture));
        const auto& field=*scene_.reflectionProbe.field;field.validate(fieldAsset.layers);
        const auto rows=field.gpuRows(fieldAsset.uvScaleOffset,fieldAsset.foldZeroSign==OctahedralEnvironment::FoldZeroSign::Positive);
        const auto bytes=VkDeviceSize(rows.size()*sizeof(ReflectionProbeField::Row));
        if(irradianceBufferBudget_&&bytes>irradianceBufferBudget_)throw std::runtime_error("Reflection field parameters exceed device storage range");
        probeFieldTexture_=std::make_unique<OctahedralEnvironmentGpu>(*rhi_,fieldAsset);
        probeFieldBuffer_=allocator_->createBuffer(bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
        std::memcpy(probeFieldBuffer_.mapped,rows.data(),std::size_t(bytes));allocator_->flush(probeFieldBuffer_,0,bytes);
        RuntimeDiagnostics::instance().info("render","Reflection field: "+std::to_string(field.probes.size())+" local probes");
    }else {
        EnvironmentImage probeImage;
        if(!scene_.reflectionProbe.texture.empty()) {
            probeImage=loadEnvironmentImage({scene_.reflectionProbe.texture,EnvironmentProjection::Auto});
            RuntimeDiagnostics::instance().info("render","Local reflection probe: "+probeImage.description);
        } else {
            probeImage.width=probeImage.height=1;probeImage.authoredMipLevels=1;
            probeImage.projection=EnvironmentProjection::CubeFaces;probeImage.rgba16f.resize(24);
            for(unsigned face=0;face<6;++face)probeImage.rgba16f[face*4+3]=0x3c00;
        }
        reflectionProbeTexture_=std::make_unique<EnvironmentCubeTexture>(*rhi_,std::move(probeImage));
    }
    scene_.irradianceVolume.validate();
    irradianceVolume_={};
    irradianceClipmap_.reset();irradianceClipmapDimensions_={1,1,1};
    std::vector<std::array<float,4>> irradianceWords(4);
    if(irradianceClipmapActive_){
        auto field=IrradianceClipmap::load(std::filesystem::u8path(scene_.irradianceVolume.asset));
        const auto bytes=sizeof(field.shaderParameters());
        if(irradianceBufferBudget_&&bytes>irradianceBufferBudget_)
            throw std::runtime_error("Irradiance clipmap parameters exceed device storage buffer range");
        irradianceClipmapDimensions_=field.dimensions;
        irradianceClipmap_=std::make_unique<IrradianceClipmapGpu>(*rhi_,field);
        RuntimeDiagnostics::instance().info("render","Irradiance clipmap: 3 layers, 6 volume textures");
    }else if(!scene_.irradianceVolume.variants.empty()){
        VkDeviceSize capacity=0;
        for(const auto& variant:scene_.irradianceVolume.variants){
            const auto grid=IrradianceVolume::load(std::filesystem::u8path(variant.asset));
            auto rows=packIrradianceGridCells(grid);
            capacity=std::max<VkDeviceSize>(capacity,rows.size()*sizeof(rows[0]));
            if(irradianceBufferBudget_&&capacity>irradianceBufferBudget_)
                throw std::runtime_error("Irradiance variant exceeds device storage buffer range");
            irradianceVariants_.push_back({grid.origin,grid.spacing,grid.dimensions,grid.basis,std::move(rows)});
        }
        irradianceFrameBuffers_.resize(kMaxFramesInFlight);
        irradianceFrameSelections_.assign(kMaxFramesInFlight,irradianceVariants_.size());
        for(auto& buffer:irradianceFrameBuffers_)
            buffer=allocator_->createBuffer(capacity,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
        RuntimeDiagnostics::instance().info("render","Irradiance grid variants: "+std::to_string(irradianceVariants_.size()));
    }else if(!scene_.irradianceVolume.asset.empty()){
        irradianceVolume_=IrradianceVolume::load(std::filesystem::u8path(scene_.irradianceVolume.asset));
        irradianceWords=packIrradianceGridCells(irradianceVolume_);
        RuntimeDiagnostics::instance().info("render","Irradiance volume: "+std::to_string(irradianceVolume_.cells.size())+" samples");
    }
    if(!irradianceClipmapActive_&&irradianceVariants_.empty()){
    const auto irradianceBytes=irradianceWords.size()*sizeof(irradianceWords[0]);
    if(irradianceBufferBudget_&&irradianceBytes>irradianceBufferBudget_)
        throw std::runtime_error("Irradiance volume exceeds device storage buffer range");
    irradianceBuffer_=allocator_->createBuffer(irradianceBytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
    std::memcpy(irradianceBuffer_.mapped,irradianceWords.data(),irradianceBytes);
    allocator_->flush(irradianceBuffer_,0,irradianceBytes);
    }
    const auto toonRamp = loadPpmTexture(rampAtlasPath_);
    uploadTextureData(
        toonRamp.pixels,
        toonRamp.width,
        toonRamp.height,
        VK_FORMAT_R8G8B8A8_UNORM,
        true,
        toonRampTexture_);
}

void CharacterSceneRenderer::createEnvironmentPrefilter() {
    if (environmentTexture_.image.image == VK_NULL_HANDLE
        || environmentTexture_.view == VK_NULL_HANDLE
        || kEnvironmentMipLevels < 2) {
        return;
    }
    constexpr VkShaderStageFlags kCompute = VK_SHADER_STAGE_COMPUTE_BIT;
    iblPrefilterSetLayout_ = rhi_->createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kCompute},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, kCompute},
    });
    const std::uint32_t prefilterCount = kEnvironmentMipLevels - 1;
    rhi::DescriptorPoolDesc pool{};
    pool.sizes = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, prefilterCount},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, prefilterCount},
    };
    pool.maxSets = prefilterCount;
    iblPrefilterPool_ = rhi_->createDescriptorPool(pool);
    iblPrefilterSets_ = rhi_->allocateDescriptorSets(
        iblPrefilterPool_, iblPrefilterSetLayout_, prefilterCount);

    environmentBaseMipView_ = rhi_->createImageView(
        environmentTexture_.image.image,
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_IMAGE_ASPECT_COLOR_BIT,
        1,
        0);
    environmentPrefilterViews_.reserve(prefilterCount);
    for (std::uint32_t level = 1; level < kEnvironmentMipLevels; ++level) {
        const VkImageView destinationView = rhi_->createImageView(
            environmentTexture_.image.image,
            VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_IMAGE_ASPECT_COLOR_BIT,
            1,
            level);
        environmentPrefilterViews_.push_back(destinationView);
        const std::size_t setIndex = level - 1;

        rhi::DescriptorImageWrite source{};
        source.set = iblPrefilterSets_[setIndex];
        source.binding = 0;
        source.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        source.view = environmentBaseMipView_;
        source.sampler = environmentTexture_.sampler;
        source.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        rhi_->writeDescriptorImage(source);

        rhi::DescriptorImageWrite destination{};
        destination.set = iblPrefilterSets_[setIndex];
        destination.binding = 1;
        destination.type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        destination.view = destinationView;
        destination.layout = VK_IMAGE_LAYOUT_GENERAL;
        rhi_->writeDescriptorImage(destination);
    }

    const auto code = azurerender::readBinaryFile(
        shaderDirectory_ + "/ibl_prefilter.comp.spv");
    const VkShaderModule shader = rhi_->createShaderModule(code);
    const rhi::PushConstantRangeDesc pushRange{
        VK_SHADER_STAGE_COMPUTE_BIT,
        sizeof(IblPrefilterPushConstants),
    };
    iblPrefilterPipelineLayout_ =
        rhi_->createPipelineLayout(iblPrefilterSetLayout_, &pushRange);
    iblPrefilterPipeline_ = rhi_->createComputePipeline(
        {shader, iblPrefilterPipelineLayout_});
    destroyUvShaderModule(shader);

    rhi_->executeOneShot([this](rhi::ICommandRecorder& commands) {
        for (std::uint32_t level = 1;
             level < kEnvironmentMipLevels;
             ++level) {
            rhi::ImageBarrierDesc toStorage{};
            toStorage.image = environmentTexture_.image.image;
            toStorage.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toStorage.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            toStorage.mipLevels = 1;
            toStorage.baseMipLevel = level;
            toStorage.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            toStorage.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toStorage.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toStorage.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            commands.imageBarrier(toStorage);

            commands.bindComputePipeline(iblPrefilterPipeline_);
            commands.bindComputeDescriptorSet(
                iblPrefilterPipelineLayout_,
                iblPrefilterSets_[level - 1]);
            const IblPrefilterPushConstants parameters{
                static_cast<float>(level)
                    / static_cast<float>(kEnvironmentMipLevels - 1),
                kIblPrefilterSamples,
            };
            commands.pushConstants(
                iblPrefilterPipelineLayout_,
                VK_SHADER_STAGE_COMPUTE_BIT,
                0,
                &parameters,
                sizeof(parameters));
            const VkExtent3D extent = {
                std::max(environmentTexture_.image.width >> level, 1U),
                std::max(environmentTexture_.image.height >> level, 1U),
                1,
            };
            commands.dispatch(
                (extent.width + 7) / 8,
                (extent.height + 7) / 8,
                1);

            rhi::ImageBarrierDesc toSampled{};
            toSampled.image = environmentTexture_.image.image;
            toSampled.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            toSampled.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toSampled.mipLevels = 1;
            toSampled.baseMipLevel = level;
            toSampled.srcStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            toSampled.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            toSampled.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            toSampled.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            commands.imageBarrier(toSampled);
        }
    });
    azurerender::RuntimeDiagnostics::instance().info(
        "render", "Character IBL: GPU-prefiltered environment mip chain");
}

void CharacterSceneRenderer::createAdditionalResources() {
    const scene::ResourceLayout layout(scene_);
    if (layout.paths.size() <= 1) {
        return;
    }
    std::uint32_t jointBase =
        static_cast<std::uint32_t>(asset_.jointMatrices.size());
    std::uint32_t textureBase =
        kSharedTextureSlots
        + kMaterialTextureSlots
            * static_cast<std::uint32_t>(asset_.materials.size());
    std::size_t globalMaterialBase = asset_.materials.size();
    for (std::size_t index = 1; index < layout.paths.size(); ++index) {
        auto resource = std::make_unique<AdditionalResource>();
        resource->path = layout.paths[index];
        resource->asset = loadGltfAsset(resource->path);
        applyMaterialBindings(resource->asset,layout.materials.at(index));
        createMeshBuffers(
            resource->asset, resource->vertexBuffer, resource->indexBuffer,resource->vertexColorBuffer);
        uploadMaterialTextures(resource->asset, resource->gpuMaterials);
        resource->jointBase = jointBase;
        resource->textureBase = textureBase;
        resource->globalMaterialBase = globalMaterialBase;
        jointBase += static_cast<std::uint32_t>(
            resource->asset.jointMatrices.size());
        textureBase += kMaterialTextureSlots
            * static_cast<std::uint32_t>(resource->asset.materials.size());
        globalMaterialBase += resource->asset.materials.size();
        additionalResources_.push_back(std::move(resource));
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "asset",
        "Additional scene resources: "
            + std::to_string(additionalResources_.size())
            + ", total joints " + std::to_string(jointBase));
}

void CharacterSceneRenderer::createUniformBuffers(bool referenceObjectRaster,float maximumSamplerLodBias) {
    // One typed, immutable record per stable asset material index.
    std::vector<PackedMaterialSurfaceProfile> profiles;
    const auto appendProfiles=[&](const LoadedAsset& mesh) {
        for(const auto& material:mesh.materials){
            const auto layer=material.environmentLighting.reflectionLayer;
            if(layer&&(!probeFieldTexture_||*layer>=probeFieldTexture_->image().arrayLayers))
                throw std::runtime_error("Material "+material.name+" reflectionLayer exceeds the scene reflection field");
            auto profile = packMaterialSurfaceProfile(material);
            if (material.projectedHairRamp.axisDiagonalPrimaryTextureFootprint) {
                for (float& bias : profile.rows[12])
                    bias = std::clamp(bias, -maximumSamplerLodBias, maximumSamplerLodBias);
            }
            profiles.push_back(profile);
        }
    };
    appendProfiles(asset_);for(const auto& resource:additionalResources_)appendProfiles(resource->asset);
    const auto profileBytes=sizeof(PackedMaterialSurfaceProfile)*profiles.size();
    if(profiles.empty()||profiles.size()>std::numeric_limits<std::uint32_t>::max()/2
        ||(irradianceBufferBudget_&&profileBytes>irradianceBufferBudget_))
        throw std::runtime_error("Material surface table exceeds the device storage budget");
    materialSurfaceProfiles_=allocator_->createBuffer(profileBytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
    std::memcpy(materialSurfaceProfiles_.mapped,profiles.data(),profileBytes);
    allocator_->flush(materialSurfaceProfiles_,0,profileBytes);
    const VkDeviceSize size=sizeof(UniformBufferObject)+(referenceObjectRaster?sizeof(SceneReferenceObjectShadowRasterArray):0);
    uniformBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        uniformBuffers_[index] = allocator_->createBuffer(
            size,
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            true);
    }
    const VkDeviceSize lightBytes =
        sizeof(RenderLightGpu) * kMaxSceneLights;
    const VkDeviceSize clusterHeaderBytes =
        sizeof(std::array<std::uint32_t, 2>)
        * kClusterGridX * kClusterGridY * kClusterGridZ * ClusteredLightGrid::kReceiverRangeCount;
    const VkDeviceSize clusterIndexBytes =
        sizeof(std::uint32_t) * kMaxClusterLightIndices;
    lightBuffers_.resize(kMaxFramesInFlight);
    clusterHeaderBuffers_.resize(kMaxFramesInFlight);
    clusterIndexBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        lightBuffers_[index] = allocator_->createBuffer(
            lightBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        clusterHeaderBuffers_[index] = allocator_->createBuffer(
            clusterHeaderBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        clusterIndexBuffers_[index] = allocator_->createBuffer(
            clusterIndexBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
    materialOriginNodes_.clear();
    materialOriginNodes_.push_back(materialOriginNodes(asset_));
    for(const auto& resource:additionalResources_)materialOriginNodes_.push_back(materialOriginNodes(resource->asset));
    std::uint64_t originRecords=0;
    if(std::any_of(materialOriginNodes_.begin(),materialOriginNodes_.end(),[](const auto& nodes){return !nodes.empty();})) {
        const scene::ResourceLayout layout(scene_);
        for(const auto& node:scene_.nodes) {
            const auto key=layout.meshKey(node.resourceId);
            if(key<materialOriginNodes_.size())originRecords+=materialOriginNodes_[key].size()
                *(scene_.nodes.size()==1?std::uint64_t(qaInstanceCount_):1U);
        }
    } else materialOriginNodes_.clear();
    const auto capacity=std::max<std::size_t>(qaInstanceCount_,scene_.nodes.size())+originRecords;
    if(capacity>std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("Material origin frame buffer exceeds GPU indexing");
    if(originRecords&&irradianceBufferBudget_&&capacity*sizeof(InstanceGpuData)>irradianceBufferBudget_)
        throw std::length_error("Material origin instances exceed the device storage range");
    instanceCapacity_=static_cast<std::uint32_t>(capacity);
    instanceBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        instanceBuffers_[index] = allocator_->createBuffer(
            static_cast<VkDeviceSize>(instanceCapacity_)
                * sizeof(InstanceGpuData),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            true);
    }
}

void CharacterSceneRenderer::createJointBuffers() {
    if (asset_.jointMatrices.empty()) {
        throw std::runtime_error("Asset has no joint-matrix fallback");
    }
    jointCapacity_ = 0;
    vertexCapacity_ = 0;
    std::vector<std::uint32_t> instanceCounts(additionalResources_.size() + 1,
        scene_.nodes.size() == 1 ? qaInstanceCount_ : 0U);
    if (scene_.nodes.size() != 1) {
        const scene::ResourceLayout layout(scene_);
        for (const auto& node : scene_.nodes) {
            const auto key = layout.meshKey(node.resourceId);
            if (key < instanceCounts.size()) ++instanceCounts[key];
        }
    }
    for (std::size_t key = 0; key <= additionalResources_.size(); ++key) {
        const auto& mesh = key == 0 ? asset_ : additionalResources_[key-1]->asset;
        const auto count = instanceCounts[key];
        jointCapacity_ += static_cast<std::uint32_t>(mesh.jointMatrices.size()) * std::max(count, 1U);
        vertexCapacity_ += static_cast<std::uint32_t>(mesh.vertices.size()) * std::max(count, 1U);
    }
    jointBuffers_.resize(kMaxFramesInFlight);
    for (auto& buffer : jointBuffers_) buffer = allocator_->createBuffer(
        sizeof(std::array<float,16>) * static_cast<VkDeviceSize>(jointCapacity_), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);

}

void CharacterSceneRenderer::createOitIndexBuffers() {
    std::size_t totalIndices = 0;
    for (const AssetPrimitive& primitive : asset_.primitives) {
        if (asset_.materials[primitive.materialIndex].alphaMode
            == AssetAlphaMode::Blend&&!opaqueSurfaceOverlay(asset_.materials[primitive.materialIndex])) {
            totalIndices += primitive.indexCount;
        }
    }
    oitIndexBufferSize_ = totalIndices * sizeof(std::uint32_t);
    if (oitIndexBufferSize_ == 0) {
        return;
    }
    oitIndexBuffers_.resize(kMaxFramesInFlight);
    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        oitIndexBuffers_[index] = allocator_->createBuffer(
            oitIndexBufferSize_,
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            true);
    }
}

void CharacterSceneRenderer::configureOcclusionExtent(const RenderContext& context) {
    conservativeExtent_=context.renderExtent;mainPassDescription_=context.scenePassDescription;
    if (mainPassDescription_ && mainPassDescription_->depthAttachment >= 0
        && mainPassDescription_->attachments.at(mainPassDescription_->depthAttachment).clearStencil) mainPassDescription_.reset();
    std::uint64_t pyramidPixels=0;for(unsigned w=context.renderExtent.width,h=context.renderExtent.height;;w=std::max(1U,w/2),h=std::max(1U,h/2)){
        pyramidPixels+=std::uint64_t(w)*h;if(w<=1&&h<=1)break;}
    conservativeAllowed_=bool(mainPassDescription_)&&context.computeShaders&&context.gpuCulling
        &&context.depthTestEnabled&&context.rasterizationSamples==VK_SAMPLE_COUNT_1_BIT
        &&context.renderExtent.width&&context.renderExtent.height&&context.renderExtent.width<=8192&&context.renderExtent.height<=8192
        &&pyramidPixels*4*kMaxFramesInFlight<=96ULL*1024*1024
        &&rhi_->supportsSampledImage(context.depthFormat,false);
}

void CharacterSceneRenderer::createOverlayDepth(const RenderContext& context) {
    configureOcclusionExtent(context);
    rasterizationSamples_=context.rasterizationSamples;
    const auto surfaceUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    const auto needsScreenNormal=[](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(),mesh.materials.end(),[](const AssetMaterial& material) {
            return material.nprDiffuse.screenLightingNormal;
        });
    };
    bool screenNormals=needsScreenNormal(asset_);
    for(const auto& resource:additionalResources_)screenNormals|=needsScreenNormal(resource->asset);
    const bool requested=screenNormals||(context.renderSettings&&context.renderSettings->screenSpaceReflection.enabled);
    const bool multisample=context.rasterizationSamples==VK_SAMPLE_COUNT_4_BIT;
    const bool fits=!multisample||std::uint64_t(context.renderExtent.width)*context.renderExtent.height*112*kMaxFramesInFlight<=SceneMultisampling::kMaximumBytes;
    const auto supported=rhi_->imageSampleCounts(VK_FORMAT_R32G32B32A32_SFLOAT,surfaceUsage);
    reflectionSurfaceFormat_=requested&&fits&&(supported&context.rasterizationSamples)
        &&rhi_->supportsSampledImage(VK_FORMAT_R32G32B32A32_SFLOAT,false)?VK_FORMAT_R32G32B32A32_SFLOAT:VK_FORMAT_R32_SFLOAT;
    if(screenNormals&&reflectionSurfaceFormat_!=VK_FORMAT_R32G32B32A32_SFLOAT)
        throw std::runtime_error("Screen surface normal snapshot exceeds format, sample or memory capabilities");
    outlineMaskViewExtent_=context.renderExtent;
    outlineMaskMaxDimension_=context.descriptorLimits.maxImageDimension2D;
    rhi::RenderPassDesc maskPass;
    maskPass.attachments={{VK_FORMAT_R8_UNORM,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false}};
    maskPass.attachments[0].samples=context.rasterizationSamples;
    maskPass.externalReadDependency=true;
    outlineMaskPass_=rhi_->createRenderPass(maskPass);
    initializeShadowHistory(context);
    if(surfaceRadianceCapable_&&context.rasterizationSamples==VK_SAMPLE_COUNT_1_BIT
        &&SurfaceRadianceCache::supported(*rhi_,context.renderExtent,static_cast<unsigned>(kMaxFramesInFlight)))
        try{surfaceRadiance_=std::make_unique<SurfaceRadianceCache>(*rhi_,context.renderExtent,static_cast<unsigned>(kMaxFramesInFlight),SurfaceRadianceCache::kMaximumBytes,kSurfaceRadianceDiagnostics,kSurfaceRadianceFrameSelection,kSurfaceRadianceFrameSelection?65536U:0U,(kSurfaceRadianceFrameSelection&&kSurfaceRadianceDiagnostics)?16U:0U);}
        catch(const std::exception& error){RuntimeDiagnostics::instance().info("render",std::string("Surface radiance allocation fallback: ")+error.what());}
    singlePassOpaquePrepared_=false;
    singlePassOpaqueActive_=false;
    singlePassNormalFormat_=context.normalFormat;
    if(context.rasterizationSamples==VK_SAMPLE_COUNT_1_BIT&&!surfaceRadiance_&&context.depthTestEnabled
        &&context.normalFormat!=VK_FORMAT_UNDEFINED
        &&(context.descriptorLimits.maxColorAttachments==0||context.descriptorLimits.maxColorAttachments>=5)
        &&rhi_->supportsSampledImage(context.normalFormat,false)
        &&rhi_->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT,false)) {
        singlePassOpaquePrepared_=true;
    }
    rhi::RenderPassDesc pass;pass.attachments={{context.sceneColorFormat,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false},
        {reflectionSurfaceFormat_,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false},
        {context.depthFormat,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,true,true,true}};
    if(surfaceRadiance_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)
        pass.attachments.push_back({SurfaceRadianceCache::format(kind),VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false});
    else if(singlePassOpaquePrepared_){
        pass.attachments.push_back({singlePassNormalFormat_,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false});
        pass.attachments.push_back({VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false});
        pass.attachments.push_back({VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,true,true,false});
    }
    pass.depthAttachment=2;pass.externalReadDependency=true;overlayDepthPass_=rhi_->createRenderPass(pass);
    createSnapshotAttachments(context);
    if(context.rasterizationSamples==VK_SAMPLE_COUNT_4_BIT){
        std::vector<SceneMultisampleDestination> destinations;
        for(unsigned frame=0;frame<kMaxFramesInFlight;++frame)
            destinations.push_back({{opaqueSceneColor_[frame].image.image,overlayDepthAttachments_[frame].image,overlaySceneDepth_[frame].image.image},
                {opaqueSceneColor_[frame].view,overlayDepthViews_[frame],overlaySceneDepth_[frame].view}});
        snapshotMultisampling_=std::make_unique<SceneMultisampling>(*rhi_,*allocator_,context.renderExtent,context.depthFormat,reflectionSurfaceFormat_,
            reflectionSurfaceFormat_==VK_FORMAT_R32G32B32A32_SFLOAT?SceneSecondaryResolve::MinimumDepthSample:SceneSecondaryResolve::Minimum,static_cast<std::uint32_t>(kMaxFramesInFlight),std::move(destinations),shaderDirectory_,true);
    }
    if(surfaceRadiance_&&kSurfaceRadianceFrameSelection&&context.depthFormat==VK_FORMAT_D32_SFLOAT
        &&std::uint64_t(context.renderExtent.width)*context.renderExtent.height*4*kMaxFramesInFlight<=64ULL*1024*1024
        &&context.scenePassDescription&&context.scenePassDescription->depthAttachment>=0){
        auto depth=context.scenePassDescription->attachments.at(context.scenePassDescription->depthAttachment);
        depth.clear=false;depth.load=true;depth.store=true;depth.initialLayout=depth.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        rhi::RenderPassDesc validation;validation.attachments={depth};validation.depthAttachment=0;
        radianceValidationPass_=rhi_->createRenderPass(validation);
        validation.attachments[0].clear=true;validation.attachments[0].load=false;
        validation.attachments[0].initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        radianceDepthCopyPass_=rhi_->createRenderPass(validation);
        for(unsigned slot=0;slot<kMaxFramesInFlight;++slot){
            auto& target=radianceValidationDepth_[slot];
            target.image=allocator_->createImage2D(context.renderExtent.width,context.renderExtent.height,VK_FORMAT_D32_SFLOAT,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
            target.view=rhi_->createImageView(target.image.image,VK_FORMAT_D32_SFLOAT,VK_IMAGE_ASPECT_DEPTH_BIT,1);
            radianceValidationFrames_[slot]=rhi_->createFramebuffer({radianceValidationPass_,{target.view},context.renderExtent.width,context.renderExtent.height});
        }
    }
    createScreenReflectionResources(context);
    if(singlePassOpaquePrepared_){createOpaqueSsrResolveDescriptors();writeOpaqueSsrResolveDescriptors();}
    const auto slots = static_cast<unsigned>(kMaxFramesInFlight);
    const auto range = context.descriptorLimits.maxStorageBufferRange;
    if (!singlePassOpaquePrepared_ && opaqueRadianceCapable_ && screenReflectionPrepared() && computeSkinningEnabled_
        && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT
        && OpaqueRadianceCache::fits(context.renderExtent,slots,range)) {
        try {
            opaqueRadiance_ = std::make_unique<OpaqueRadianceCache>(*rhi_,context.renderExtent,slots,range,
                readBinaryFile(shaderDirectory_ + "/shadow_history_clear.comp.spv"));
        } catch (const std::exception& error) {
            RuntimeDiagnostics::instance().info("render",std::string("Opaque radiance storage fallback: ") + error.what());
        }
    }
    if(objectShadowPrepared_){
        constexpr auto format=VK_FORMAT_R32_UINT;
        referenceObjectIdFallback_=allocator_->createImage2D(1,1,format,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        referenceObjectIdFallbackView_=rhi_->createImageView(referenceObjectIdFallback_.image,format,VK_IMAGE_ASPECT_COLOR_BIT,1);
        rhi_->executeOneShot([image=referenceObjectIdFallback_.image](rhi::ICommandRecorder& commands){
            commands.imageBarrier({image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,VK_ACCESS_TRANSFER_WRITE_BIT});
            commands.clearColorImage(image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,{});
            commands.imageBarrier({image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,1,
                VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT});
        });
    }
    if (referenceDepthRequested(context)) {
        const auto usesStencil = [](const LoadedAsset& asset) {
            return std::any_of(asset.primitives.begin(), asset.primitives.end(), [&](const AssetPrimitive& primitive) {
                return primitive.indexCount && asset.materials[primitive.materialIndex].referenceDepthStencil
                    != AssetMaterial::ReferenceDepthStencil::Ordinary;
            });
        };
        const bool stencilEnabled = usesStencil(asset_) || std::any_of(additionalResources_.begin(), additionalResources_.end(),
            [&](const auto& resource) { return usesStencil(resource->asset); });
        referenceSceneDepth_=std::make_unique<SceneReferenceDepthTargets>(*rhi_,context.renderExtent,
            static_cast<unsigned>(kMaxFramesInFlight),referenceVisibilityRequested(context),stencilEnabled);
    }
    if(referenceObjectVisibilityRequested(context)){
        const ScreenObjectVisibilityNumerics deviceNumerics;
        const auto& numerics=context.referenceObjectVisibilityNumerics?*context.referenceObjectVisibilityNumerics:deviceNumerics;
        referenceObjectVisibility_=std::make_unique<ScreenObjectVisibilityGpu>(*rhi_,context.renderExtent,
            static_cast<unsigned>(kMaxFramesInFlight),ScreenObjectVisibilityShaders::load(shaderDirectory_),numerics);
        referenceObjectVisibilityNumerics_=context.referenceObjectVisibilityNumerics;
    }
}
void CharacterSceneRenderer::createSnapshotAttachments(const RenderContext& context) {
    for(std::size_t frame=0;frame<kMaxFramesInFlight;++frame){
        auto& color=opaqueSceneColor_[frame];
        color.image=allocator_->createImage2D(context.renderExtent.width,context.renderExtent.height,context.sceneColorFormat,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
        color.view=rhi_->createImageView(color.image.image,context.sceneColorFormat,VK_IMAGE_ASPECT_COLOR_BIT,1);
        auto& target=overlaySceneDepth_[frame];
        target.image=allocator_->createImage2D(context.renderExtent.width,context.renderExtent.height,reflectionSurfaceFormat_,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
        target.view=rhi_->createImageView(target.image.image,reflectionSurfaceFormat_,VK_IMAGE_ASPECT_COLOR_BIT,1);
        rhi::SamplerDesc sampler;sampler.filter=VK_FILTER_NEAREST;sampler.addressU=sampler.addressV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        target.sampler=rhi_->createSampler(sampler);
        auto& depth=overlayDepthAttachments_[frame];
        const VkImageUsageFlags depthUsage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
            |(singlePassOpaquePrepared_?VK_IMAGE_USAGE_SAMPLED_BIT:0U);
        depth=allocator_->createImage2D(context.renderExtent.width,context.renderExtent.height,context.depthFormat,depthUsage);
        overlayDepthViews_[frame]=rhi_->createImageView(depth.image,context.depthFormat,VK_IMAGE_ASPECT_DEPTH_BIT,1);
        std::vector<VkImageView> attachments{color.view,target.view,overlayDepthViews_[frame]};
        if(surfaceRadiance_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)attachments.push_back(surfaceRadiance_->texture(static_cast<unsigned>(frame),kind).view);
        else if(singlePassOpaquePrepared_){
            const auto createTarget=[&](GpuTexture& out,VkFormat format){
                out.image=allocator_->createImage2D(context.renderExtent.width,context.renderExtent.height,format,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);
                out.view=rhi_->createImageView(out.image.image,format,VK_IMAGE_ASPECT_COLOR_BIT,1);
            };
            createTarget(singlePassNormal_[frame],singlePassNormalFormat_);
            createTarget(singlePassSsrResponse_[frame],VK_FORMAT_R16G16B16A16_SFLOAT);
            createTarget(singlePassSsrAmbient_[frame],VK_FORMAT_R16G16B16A16_SFLOAT);
            attachments.push_back(singlePassNormal_[frame].view);
            attachments.push_back(singlePassSsrResponse_[frame].view);
            attachments.push_back(singlePassSsrAmbient_[frame].view);
        }
        overlayDepthFramebuffers_[frame]=rhi_->createFramebuffer({overlayDepthPass_,attachments,context.renderExtent.width,context.renderExtent.height});
    }
}

void CharacterSceneRenderer::releaseSnapshotAttachments() {
    for(std::size_t i=0;i<kMaxFramesInFlight;++i){
        if(outlineMaskFramebuffers_[i])rhi_->destroyFramebuffer(outlineMaskFramebuffers_[i]);outlineMaskFramebuffers_[i]=VK_NULL_HANDLE;
        auto& mask=outlineMasks_[i];if(mask.view)rhi_->destroyImageView(mask.view);allocator_->destroyImage(mask.image);mask={};
        if(overlayDepthFramebuffers_[i])rhi_->destroyFramebuffer(overlayDepthFramebuffers_[i]);overlayDepthFramebuffers_[i]=VK_NULL_HANDLE;
        if(overlayDepthViews_[i])rhi_->destroyImageView(overlayDepthViews_[i]);overlayDepthViews_[i]=VK_NULL_HANDLE;
        allocator_->destroyImage(overlayDepthAttachments_[i]);
        auto& color=opaqueSceneColor_[i];if(color.view)rhi_->destroyImageView(color.view);allocator_->destroyImage(color.image);color={};
        auto& t=overlaySceneDepth_[i];if(t.view)rhi_->destroyImageView(t.view);if(t.sampler)rhi_->destroySampler(t.sampler);allocator_->destroyImage(t.image);t={};
        for(auto* sp:{&singlePassNormal_[i],&singlePassSsrResponse_[i],&singlePassSsrAmbient_[i]}){
            if(sp->view)rhi_->destroyImageView(sp->view);
            if(sp->sampler)rhi_->destroySampler(sp->sampler);
            allocator_->destroyImage(sp->image);
            *sp={};
        }
    }
}
void CharacterSceneRenderer::createOpaqueSsrResolveDescriptors() {
    destroyOpaqueSsrResolveDescriptors();
    const std::vector<rhi::DescriptorBindingDesc> bindings{
        {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {4,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {5,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    opaqueSsrResolveLayout_=rhi_->createDescriptorSetLayout(bindings);
    const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT,sizeof(std::uint32_t)};
    opaqueSsrResolvePipelineLayout_=rhi_->createPipelineLayout(opaqueSsrResolveLayout_,&push);
    const auto frameCount=static_cast<std::uint32_t>(kMaxFramesInFlight);
    rhi::DescriptorPoolDesc pool{};
    pool.sizes={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,frameCount*5U},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,frameCount}};
    pool.maxSets=frameCount;
    opaqueSsrResolvePool_=rhi_->createDescriptorPool(pool);
    const auto sets=rhi_->allocateDescriptorSets(opaqueSsrResolvePool_,opaqueSsrResolveLayout_,frameCount);
    for(std::size_t frame=0;frame<kMaxFramesInFlight;++frame)opaqueSsrResolveSets_[frame]=sets.at(frame);
}
void CharacterSceneRenderer::writeOpaqueSsrResolveDescriptors() {
    if(!singlePassOpaquePrepared_)return;
    for(std::size_t frame=0;frame<kMaxFramesInFlight;++frame){
        if(!opaqueSsrResolveSets_[frame])continue;
        const VkSampler sampler=overlaySceneDepth_[frame].sampler;
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame],0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            opaqueSceneColor_[frame].view,sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame],1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            overlayDepthViews_[frame],sampler,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame],2,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            singlePassNormal_[frame].view,sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame],3,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            singlePassSsrResponse_[frame].view,sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame],4,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            singlePassSsrAmbient_[frame].view,sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        const VkImageView reflView=(screenReflectionPrepared()&&reflectionDescriptorPublished_[frame])
            ?screenReflectionOutput(static_cast<unsigned>(frame)).view:reflectionFallbackView_;
        const VkImageLayout reflLayout=(screenReflectionPrepared()&&reflectionDescriptorPublished_[frame])
            ?screenReflectionOutput(static_cast<unsigned>(frame)).layout:VK_IMAGE_LAYOUT_GENERAL;
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame],5,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            reflView,VK_NULL_HANDLE,reflLayout});
    }
}
void CharacterSceneRenderer::destroyOpaqueSsrResolveDescriptors() noexcept {
    if(!rhi_)return;
    opaqueSsrResolveSets_.fill(VK_NULL_HANDLE);
    if(opaqueSsrResolvePool_){rhi_->destroyDescriptorPool(opaqueSsrResolvePool_);opaqueSsrResolvePool_=VK_NULL_HANDLE;}
    if(opaqueSsrResolvePipelineLayout_){rhi_->destroyPipelineLayout(opaqueSsrResolvePipelineLayout_);opaqueSsrResolvePipelineLayout_=VK_NULL_HANDLE;}
    if(opaqueSsrResolveLayout_){rhi_->destroyDescriptorSetLayout(opaqueSsrResolveLayout_);opaqueSsrResolveLayout_=VK_NULL_HANDLE;}
}
void CharacterSceneRenderer::recordSinglePassOpaqueResolve(const RenderContext& context,
    const SceneInstanceSnapshot& snapshot,rhi::ICommandRecorder& commands,SceneSubmissionCounters* counters) {
    if(!opaqueSsrResolvePipeline_||!opaqueSsrResolveSets_[snapshot.frameIndex])return;
    commands.bindPipeline(opaqueSsrResolvePipeline_);
    commands.bindDescriptorSet(opaqueSsrResolvePipelineLayout_,opaqueSsrResolveSets_[snapshot.frameIndex]);
    const std::uint32_t ssrEnabled=(screenReflectionPrepared()&&reflectionActive_[snapshot.frameIndex])?1U:0U;
    commands.pushConstants(opaqueSsrResolvePipelineLayout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,&ssrEnabled,sizeof(ssrEnabled));
    commands.draw(3);
    if(counters){++counters->pipelineBinds;++counters->descriptorSetBinds;++counters->pushConstantUpdates;++counters->drawCalls;}
    if(bindlessTextures_){
        commands.bindDescriptorSet(pipelineLayout_,descriptorSets_[context.currentFrame]);
        if(counters)++counters->descriptorSetBinds;
    }
}
void CharacterSceneRenderer::destroyOverlayDepth(){
    destroyShadowHistory();
    const auto releasePipelines = [&](auto& groups) {
        for (auto& group : groups) {
            for (auto& pipeline : group) {
                if (pipeline) rhi_->destroyPipeline(pipeline);
                pipeline = VK_NULL_HANDLE;
            }
        }
    };
    releasePipelines(referenceSceneDepthPipelines_);
    releasePipelines(referenceSceneVisibilityPipelines_);
    releasePipelines(referenceSceneOutlineDepthPipelines_);
    pendingReferenceDepth_.reset();
    submittedReferenceDepth_.reset();
    referenceObjectVisibility_.reset();
    referenceObjectVisibilityNumerics_.reset();
    referenceSceneDepth_.reset();
    if(referenceObjectIdFallbackView_)rhi_->destroyImageView(referenceObjectIdFallbackView_);
    referenceObjectIdFallbackView_=VK_NULL_HANDLE;
    allocator_->destroyImage(referenceObjectIdFallback_);
    destroyConservativeOcclusion();
    destroyOpaqueSsrResolveDescriptors();
    destroyScreenReflectionResources();
    snapshotMultisampling_.reset();
    releaseSnapshotAttachments();
    surfaceRadiance_.reset();
    opaqueRadiance_.reset();
    opaqueRadianceActive_ = false;
    singlePassOpaquePrepared_ = false;
    singlePassOpaqueActive_ = false;
    if(overlayDepthPass_)rhi_->destroyRenderPass(overlayDepthPass_);overlayDepthPass_=VK_NULL_HANDLE;
    if(outlineMaskPass_)rhi_->destroyRenderPass(outlineMaskPass_);outlineMaskPass_=VK_NULL_HANDLE;
}
void CharacterSceneRenderer::recordOverlayDepth(const RenderContext& context,const SceneInstanceSnapshot& snapshot,rhi::ICommandRecorder& commands){
    bool depthShell=false;
    bool compositeReceiver=false;
    bool colorRequired=screenSpaceReflectionActive(snapshot.settings.screenSpaceReflection,
        snapshot.settings.sceneLightingEnabled,qaIsolationMode_,!(qaEffectMode_==5&&!qaEffectEnabled_));
    bool sampled=colorRequired||viewFog_!=nullptr;
    if(snapshot.settings.sceneLightingEnabled&&snapshot.settings.nprLighting.enabled&&!(qaEffectMode_==4&&!qaEffectEnabled_)) {
        const auto& lights=frameLights_.lights();
        sampled|=std::any_of(lights.begin(),lights.end(),[](const RenderLight& light){
            const auto& response=light.shape.characterResponse;
            return response.present&&(response.specialMode==LightShape::CharacterResponse::SpecialMode::ScreenRim
                ||response.specialMode==LightShape::CharacterResponse::SpecialMode::MaterialRim)
                &&light.shape.receivers.characters&&light.intensity>0;
        });
    }
    for(const auto& span:snapshot.visibleSpans){
        const auto& mesh=span[0]==0?asset_:additionalResources_[span[0]-1]->asset;
        for(const auto& material:mesh.materials) {
            sampled|=material.nprDiffuse.screenLightingNormal;
            colorRequired|=material.nprDiffuse.screenLightingNormal;
            sampled|=(material.materialFeatures&(MaterialFeatureBrowOverlay|MaterialFeatureSceneTint|MaterialFeatureSceneRefraction|MaterialFeatureUnlitTextureLayers))!=0;
            colorRequired|=(material.materialFeatures&(MaterialFeatureSceneRefraction|MaterialFeatureSceneTint))!=0||opaqueSurfaceOverlay(material);
            compositeReceiver|=material.multiplyReceiver!=AssetMaterial::MultiplyReceiver::Unrestricted;
            depthShell|=material.outlineSurface.present&&material.outlineSurface.depthPrepass;
        }
    }
    if(!sampled&&!compositeReceiver&&!depthShell&&!snapshot.singlePassOpaqueActive)return;
    colorRequired|=compositeReceiver||snapshot.singlePassOpaqueActive;
    if(colorRequired&&context.depthTestEnabled)
        recordDepthCoverage(context,snapshot,commands,DepthCoverageMode::SnapshotPrefill);
    recordDepthCoverage(context,snapshot,commands,colorRequired?DepthCoverageMode::SnapshotColor:DepthCoverageMode::SnapshotDepth);
    if(colorRequired)recordSurfaceOverlays(context,snapshot,commands,true);
    if(depthShell&&!colorRequired)recordOutlineShells(context,snapshot,commands,snapshot.visibleSpans,OutlineShellPass::SnapshotDepth);
}

void CharacterSceneRenderer::recordDepthCoverage(const RenderContext& context,const SceneInstanceSnapshot& snapshot,
    rhi::ICommandRecorder& commands,DepthCoverageMode mode,SceneSubmissionCounters* counters){
    const bool validation=mode==DepthCoverageMode::RadianceValidation;
    const bool referenceDepth=mode==DepthCoverageMode::ReferenceDepth;
    const bool visibilityInputs=referenceDepth&&referenceVisibilityActive();
    const float normalAxes=visibilityInputs?static_cast<float>(referencePositionFrameCode(referenceCamera_->descriptor().frame)):0.F;
    const bool mainPrefill=mode==DepthCoverageMode::MainPrefill;
    const bool prefill=mainPrefill||mode==DepthCoverageMode::SnapshotPrefill;
    const bool colorRequired=mode==DepthCoverageMode::SnapshotColor;
    commands.bindVertexStream(1,whiteVertexColorBuffer_.buffer,0);
    const auto& prefillPipelines=mainPrefill?mainPrefillPipelines_:snapshotPrefillPipelines_;
    const auto& coveredPrefillPipelines=mainPrefill?mainCoveredPrefillPipelines_:snapshotCoveredPrefillPipelines_;
    commands.setViewport(static_cast<float>(context.renderExtent.width),static_cast<float>(context.renderExtent.height));commands.setScissor(context.renderExtent);
    if(bindlessTextures_){
        commands.bindDescriptorSet(pipelineLayout_,descriptorSets_[context.currentFrame]);
        if(counters)++counters->descriptorSetBinds;
    }
    // The reference depth clip interval is independent of the main camera's device depth.
    std::vector<std::array<std::uint32_t,3>> referenceSpans;
    if(referenceDepth)referenceSpans=referenceDepthSpans(snapshot.instances);
    const auto& spans=referenceDepth?referenceSpans:snapshot.visibleSpans;
    const bool stencilEnabled = referenceDepth && referenceSceneDepth_->stencilEnabled();
    const auto recordSpan = [&](std::size_t spanIndex, bool respectStencil) {
        const auto& span=spans[spanIndex];
        const auto key=span[0],first=span[1],count=span[2];const auto& mesh=key==0?asset_:additionalResources_[key-1]->asset;
        const auto textureBase=key==0?kSharedTextureSlots:additionalResources_[key-1]->textureBase;
        const auto materialBase=key==0?0:additionalResources_[key-1]->globalMaterialBase;
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key),0);commands.bindIndexBuffer(snapshot.buffers.indices.at(key),0);
        for(const auto& primitive:mesh.primitives){
            const auto& m=mesh.materials[primitive.materialIndex];if(m.alphaMode==AssetAlphaMode::Blend||m.materialClass==AssetMaterialClass::Overlay)continue;
            if (stencilEnabled && (m.referenceDepthStencil == AssetMaterial::ReferenceDepthStencil::Respect) != respectStencil)
                continue;
            if(referenceDepth&&m.alphaMode==AssetAlphaMode::Mask&&(m.materialFeatures&MaterialFeatureEyeRadialSurface)!=0)
                throw std::invalid_argument("Scene reference depth requires an authored coverage texture coordinate");
            if(validation){
                if(!radianceSelectionMaterial(m))continue;bool complete=true;
                const auto pi=static_cast<std::size_t>(&primitive-mesh.primitives.data());
                for(std::uint32_t i=0;i<count;++i)complete&=snapshot.buffers.conservativeSlots.at(snapshot.buffers.conservativeOffsets.at(first+i)+pi)!=UINT32_MAX;
                if(!complete)continue;
            }

            if(!mainPrefill&&!referenceDepth&&m.nprDiffuse.screenLightingNormal)continue;
            if(prefill&&m.alphaMode!=AssetAlphaMode::Opaque)continue;
            if(mainPrefill&&(m.materialFeatures&(MaterialFeatureSceneTint|MaterialFeatureMultiplyComposite))!=0)continue;
            if(m.showcasePlatform>.5F&&!snapshot.settings.characterPresentation.platformEnabled)continue;
            const bool mirrored=primitiveMirroredTransform(snapshot.instances.at(first).model,
                snapshot.gizmo,&primitive-mesh.primitives.data());
            // Radial eyes can transform the alpha-test UV before coverage.
            const bool simpleDepth=!colorRequired&&!(m.alphaMode==AssetAlphaMode::Mask
                &&(m.materialFeatures&MaterialFeatureEyeRadialSurface)!=0);
            const bool ordinaryColor=colorRequired&&ordinaryOpaqueMaterial(m)&&rasterizationSamples_==VK_SAMPLE_COUNT_1_BIT;
            const auto classPipeline=materialClassPipeline(m,mirrored,true);
            const bool classColor=colorRequired&&!ordinaryOpaqueMaterial(m)&&fullyCoveredClassMaterial(m,1.F)
                &&rasterizationSamples_==VK_SAMPLE_COUNT_1_BIT&&classPipeline!=VK_NULL_HANDLE;
            const auto depthPipeline=prefill?prefillPipelines[m.doubleSided?2:mirrored?1:0]
                :simpleDepth?(m.coverageTexture.present?snapshotCoveragePipelines_:snapshotDepthOnlyPipelines_)[m.doubleSided?2:mirrored?1:0]
                :ordinaryOpaqueMaterial(m)?ordinaryOpaqueSnapshotPipelines_[surfaceFacingIndex(m.doubleSided,mirrored)]
                :(m.materialFeatures&MaterialFeatureHairPixelIntegral)?hairIntegralPipeline(m,mirrored,true)
                :classPipeline?classPipeline
                :overlayDepthPipelines_[surfaceFacingIndex(m.doubleSided,mirrored)];
            if(referenceDepth){
                const auto& pipelines=visibilityInputs?referenceSceneVisibilityPipelines_:referenceSceneDepthPipelines_;
                const auto stencilRole = stencilEnabled ? static_cast<std::size_t>(m.referenceDepthStencil) : 0;
                commands.bindPipeline(pipelines[stencilRole][m.doubleSided?2:mirrored?1:0]);
            }
            else if(!prefill&&!ordinaryColor&&!classColor)commands.bindPipeline(materialUvPipeline(m,validation?ordinaryRadianceValidationPipelines_[surfaceFacingIndex(m.doubleSided,mirrored)]:(simpleDepth?depthPipeline:materialLightingPipeline(m,depthPipeline))));
            const auto set=bindlessTextures_?context.currentFrame:context.currentFrame*totalMaterialCount()+materialBase+primitive.materialIndex;
            if(!bindlessTextures_){commands.bindDescriptorSet(pipelineLayout_,descriptorSets_[set]);if(counters)++counters->descriptorSetBinds;}
            if(counters&&!prefill&&!ordinaryColor&&!classColor)++counters->pipelineBinds;
            MaterialPushConstants material{m.alphaCutoff,static_cast<std::uint32_t>(m.alphaMode),m.emissiveStrength,m.showcasePlatform,
                m.aoColor,m.lamShadowColor,m.materialClass==AssetMaterialClass::Hair?m.hairViewParameters:m.matcapColor,
                m.hairParameters,m.styleParameters,m.featureParameters,static_cast<unsigned>(m.materialClass),materialFeaturesForFrame(m),m.materialProfileVersion,
                static_cast<std::uint32_t>((materialBase+primitive.materialIndex)<<1U)};
            if(visibilityInputs){
                const auto& hair=m.projectedHairRamp;
                float normalMode=hair.present?(hair.materialSnapshotNormal?2.F:1.F):0.F;
                if (m.sampledReferenceNormal) normalMode = 3.F;
                if (m.geometricReferenceNormal) normalMode = 4.F;
                if (m.hairPointMipReferenceNormal) {
                    normalMode = 5.F;
                    const float maximumBias = context.descriptorLimits.maxSamplerLodBias;
                    // The reference visibility shader consumes the first style lane as the sampler bias.
                    material.styleParameters[0] = std::clamp(m.textureSettings[1].mipBias, -maximumBias, maximumBias);
                }
                material.hairParameters={normalMode,hair.surfaceNormalScale,hair.tangentSign,normalAxes};
            }
            commands.pushConstants(pipelineLayout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,&material,sizeof(material));
            if(counters)++counters->pushConstantUpdates;
            MorphPushConstants morph{};morph.weights=snapshot.settings.morphWeights;morph.textureBaseIndex=textureBase+primitive.materialIndex*kMaterialTextureSlots;
            if(m.outlineSurface.projectSurface)morph.weights[1]=snapshot.settings.antiAliasing==2?2.F:1.F;
            morph.gizmoTransform=primitiveGizmoTransform(snapshot.gizmo,&primitive-mesh.primitives.data());
            VkPipeline boundPrefill=VK_NULL_HANDLE;
            forEachPrimitiveOpacityRun(snapshot.nodeWorldOpacities,primitive.nodeIndex,first,count,[&](const PrimitiveOpacityRun& run) {
                if (run.opacity == 0 || (validation&&run.opacity!=1.F)) return;
                if(prefill){
                    const auto facing=m.doubleSided?2:mirrored?1:0;
                    const auto selected=rasterizationSamples_==VK_SAMPLE_COUNT_1_BIT&&fullyCoveredPrefill(m,run.opacity)
                        ?coveredPrefillPipelines[facing]:depthPipeline;
                    if(selected!=boundPrefill){commands.bindPipeline(selected);boundPrefill=selected;if(counters)++counters->pipelineBinds;}
                }else if(ordinaryColor){
                    const auto selected=materialLightingPipeline(m,ordinaryOpaquePipeline(m,mirrored,true,run.opacity));
                    if(selected!=boundPrefill){commands.bindPipeline(selected);boundPrefill=selected;if(counters)++counters->pipelineBinds;}
                }else if(classColor){
                    const auto selected=materialLightingPipeline(m,materialClassPipeline(m,mirrored,true,run.opacity));
                    if(selected!=boundPrefill){commands.bindPipeline(selected);boundPrefill=selected;if(counters)++counters->pipelineBinds;}
                }
                if(surfaceRadiance_&&!referenceDepth){const auto first=primitive.firstIndex<=UINT32_MAX&&primitive.indexCount<=UINT32_MAX-primitive.firstIndex
                    ?static_cast<std::uint32_t>(primitive.firstIndex):UINT32_MAX;std::memcpy(&morph.weights[0],&first,4);}
                if (opaqueRadianceActive_ && ((ordinaryColor && opaqueRadianceMaterial(m,run.opacity))
                    || (classColor && reusableFabric(m,run.opacity)))) {
                    const std::uint32_t firstIndex = primitive.firstIndex;
                    std::memcpy(&morph.weights[0],&firstIndex,4);
                    std::memcpy(&morph.weights[1],&outlineMaskViewExtent_.width,4);
                }
                morph.nodeOpacity=run.opacity;
                commands.pushConstants(pipelineLayout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,sizeof(material),&morph,sizeof(morph));
                if(validation){
                    const auto pi=static_cast<std::size_t>(&primitive-mesh.primitives.data());
                    for(std::uint32_t i=0;i<run.instanceCount;++i){const auto slot=snapshot.buffers.conservativeSlots.at(snapshot.buffers.conservativeOffsets.at(run.firstInstance+i)+pi);
                        commands.pushConstants(pipelineLayout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,136,&slot,4);
                        commands.drawIndexedIndirect(snapshot.buffers.conservativeIndirect,VkDeviceSize(slot)*20,1,20);}
                }else commands.drawIndexed(primitive.indexCount,primitive.firstIndex,run.instanceCount,
                    materialOriginFirstInstance(m,&snapshot,run.firstInstance,run.instanceCount));
                if(counters){++counters->pushConstantUpdates;++counters->drawCalls;}
            });
        }
        // Finish this resource's depth footprint before a later resource can
        // contribute background colors or normals behind the expanded shell.
        if(colorRequired)recordOutlineShells(context,snapshot,commands,spans,OutlineShellPass::SnapshotDepth,counters,spanIndex);
    };
    for (std::size_t spanIndex = 0; spanIndex < spans.size(); ++spanIndex)
        recordSpan(spanIndex, false);
    // Resolve the nearest ordinary or protected surface before any respecting draw.
    if (stencilEnabled)
        for (std::size_t spanIndex = 0; spanIndex < spans.size(); ++spanIndex)
            recordSpan(spanIndex, true);
    if(referenceDepth)recordOutlineShells(context,snapshot,commands,spans,OutlineShellPass::ReferenceDepth);
}

#include "CharacterOutlinePass.inc"

#include "CharacterMotionPass.inc"
#include "CharacterOcclusionPass.inc"
#include "CharacterRadianceSelection.inc"

#include "CharacterMaterialSampling.inc"
#include "CharacterSurfaceOverlays.inc"


void CharacterSceneRenderer::createDescriptorPool() {
    rhi::DescriptorPoolDesc poolDesc{};
    if (bindlessTextures_) {
        const std::uint32_t frameCount =
            static_cast<std::uint32_t>(kMaxFramesInFlight);
        const std::uint32_t textureSlots =
            kSharedTextureSlots
            + kMaterialTextureSlots
                * static_cast<std::uint32_t>(totalMaterialCount());
        poolDesc.sizes = {
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, frameCount},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             frameCount * (textureSlots + 4 + (surfaceRadianceCapable_?(kSurfaceRadianceFrameSelection?5U:4U):0U) + (irradianceClipmapActive_?6U:0U) + (viewFog_?2U:0U) + (outlineProjectionEnabled_?static_cast<std::uint32_t>(totalMaterialCount()):0))},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, frameCount*(objectShadowPrepared_?4U:1U)},
            {VK_DESCRIPTOR_TYPE_SAMPLER, frameCount},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, frameCount * ((outlineProjectionEnabled_?12U:11U)+(probeFieldActive_?1U:0U)+(viewFog_?1U:0U)+(surfaceRadianceCapable_&&kSurfaceRadianceDiagnostics?1U:0U)+(surfaceRadianceCapable_&&kSurfaceRadianceFrameSelection?1U:0U)+(opaqueRadianceCapable_?1U:0U)+(shadowHistory_?3U:0U))},
        };
        poolDesc.sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,frameCount});
        poolDesc.maxSets = frameCount;
        descriptorPool_ = rhi_->createDescriptorPool(poolDesc);
        return;
    }
    const std::uint32_t descriptorCount =
        static_cast<std::uint32_t>(kMaxFramesInFlight * totalMaterialCount());
    poolDesc.sizes = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, descriptorCount},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, descriptorCount * ((outlineProjectionEnabled_?16U:15U)+(surfaceRadianceCapable_?(kSurfaceRadianceFrameSelection?5U:4U):0U)+(irradianceClipmapActive_?6U:0U)+(viewFog_?2U:0U))},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, descriptorCount*(objectShadowPrepared_?4U:1U)},
        {VK_DESCRIPTOR_TYPE_SAMPLER, descriptorCount},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, descriptorCount * ((outlineProjectionEnabled_?12U:11U)+(probeFieldActive_?1U:0U)+(viewFog_?1U:0U)+(surfaceRadianceCapable_&&kSurfaceRadianceDiagnostics?1U:0U)+(surfaceRadianceCapable_&&kSurfaceRadianceFrameSelection?1U:0U)+(shadowHistory_?3U:0U))},
    };
    poolDesc.sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,descriptorCount});
    poolDesc.maxSets = descriptorCount;
    descriptorPool_ = rhi_->createDescriptorPool(poolDesc);
}

void CharacterSceneRenderer::createDescriptorSetLayout() {
    if (bindlessTextures_) {
        const std::uint32_t textureSlots =
            kSharedTextureSlots
            + kMaterialTextureSlots
                * static_cast<std::uint32_t>(totalMaterialCount());
        std::vector<rhi::DescriptorBindingDesc> bindings={
            {0,
             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
             1,
             VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
            {1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             textureSlots,
             VK_SHADER_STAGE_FRAGMENT_BIT},
            {9,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {28,VK_DESCRIPTOR_TYPE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {10,
             VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             1,
             VK_SHADER_STAGE_VERTEX_BIT},
            {13,
             VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             1,
             VK_SHADER_STAGE_VERTEX_BIT},
            {14,
             VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             1,
             VK_SHADER_STAGE_FRAGMENT_BIT},
            {15,
             VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             1,
             VK_SHADER_STAGE_FRAGMENT_BIT},
            {16,
             VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
             1,
             VK_SHADER_STAGE_FRAGMENT_BIT},
            {17, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
            {18, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            {19, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            {20,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {21,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT},
            {22,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT},
            {23,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {24,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {26,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
            {27,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        };
        if(probeFieldActive_)bindings.push_back({33,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(viewFog_){bindings.push_back({34,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});bindings.push_back({35,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});bindings.push_back({36,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});}
        if(irradianceClipmapActive_)bindings.push_back({32,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,6,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(objectShadowPrepared_)for(const auto binding:{29U,50U,51U})
            bindings.push_back({binding,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(outlineProjectionEnabled_) {
            bindings.push_back({30,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT});
            bindings.push_back({31,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,static_cast<std::uint32_t>(totalMaterialCount()),VK_SHADER_STAGE_VERTEX_BIT});
        }
        bindings.push_back({37,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if (opaqueRadianceCapable_) bindings.push_back({38,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(surfaceRadianceCapable_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)
            bindings.push_back({38U+kind,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(surfaceRadianceCapable_&&kSurfaceRadianceDiagnostics)bindings.push_back({42,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(surfaceRadianceCapable_&&kSurfaceRadianceFrameSelection){
            bindings.push_back({43,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT|VK_SHADER_STAGE_COMPUTE_BIT});
            bindings.push_back({44,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});}
        if(shadowHistory_)for(unsigned binding:{45U,46U,49U})bindings.push_back({binding,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        descriptorSetLayout_=rhi_->createDescriptorSetLayout(bindings);
        return;
    }
    constexpr VkShaderStageFlags kFragment = VK_SHADER_STAGE_FRAGMENT_BIT;
    std::vector<rhi::DescriptorBindingDesc> bindings={
        {0,
         VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
         1,
         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {9, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, kFragment},
        {28, VK_DESCRIPTOR_TYPE_SAMPLER, 1, kFragment},
        {10, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
        {11, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {12, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
        {14, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragment},
        {15, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragment},
        {16, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, kFragment},
        {17, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
        {18, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {19, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, kFragment},
        {20,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,kFragment},
        {21,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT},
        {22,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT},
        {23,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,kFragment},
        {24,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,kFragment},
        {25,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,kFragment},
        {26,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,kFragment},
        {27,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,kFragment},
    };
    if(probeFieldActive_)bindings.push_back({33,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,kFragment});
    if(viewFog_){bindings.push_back({34,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,kFragment});bindings.push_back({35,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,kFragment});bindings.push_back({36,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,kFragment});}
    if(irradianceClipmapActive_)bindings.push_back({32,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,6,kFragment});
    if(objectShadowPrepared_)for(const auto binding:{29U,50U,51U})
        bindings.push_back({binding,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,kFragment});
    if(outlineProjectionEnabled_) {
        bindings.push_back({30,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT});
        bindings.push_back({31,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_VERTEX_BIT});
    }
    bindings.push_back({37,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(surfaceRadianceCapable_)for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)
            bindings.push_back({38U+kind,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(surfaceRadianceCapable_&&kSurfaceRadianceDiagnostics)bindings.push_back({42,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        if(surfaceRadianceCapable_&&kSurfaceRadianceFrameSelection){
            bindings.push_back({43,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT|VK_SHADER_STAGE_COMPUTE_BIT});
            bindings.push_back({44,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT});}
        if(shadowHistory_)for(unsigned binding:{45U,46U,49U})bindings.push_back({binding,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT});
        descriptorSetLayout_=rhi_->createDescriptorSetLayout(bindings);
}

void CharacterSceneRenderer::createDescriptorSets() {
    reflectionDescriptorPublished_.fill(false);
    referenceMaterialVisibilityBound_.fill(false);
    objectShadowBoundViews_.fill(objectShadowPrepared_&&objectShadowAtlas_->view()?objectShadowAtlas_->view():shadowImageView_);
    const auto writeProjection=[this](VkDescriptorSet set,std::size_t material) {
        if(!outlineProjectionEnabled_)return;
        const auto& buffer=outlineProjection_->buffer();
        rhi_->writeDescriptorBuffer({set,30,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,buffer.buffer,buffer.size});
        const auto& masks=outlineProjection_->masks();
        if(bindlessTextures_) {
            rhi::DescriptorImageArrayWrite write{};write.set=set;write.binding=31;
            for(const auto& mask:masks)write.elements.push_back({mask.sampler,mask.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorImageArray(write);
        }else {
            const auto& mask=masks.at(material);
            rhi_->writeDescriptorImage({set,31,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,mask.view,mask.sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
    };
    const auto writeRadiance=[&](VkDescriptorSet set,unsigned frame){
        const auto& irradianceData=irradianceClipmap_?irradianceClipmap_->parameters():
            irradianceFrameBuffers_.empty()?irradianceBuffer_:irradianceFrameBuffers_.at(frame);
        rhi_->writeDescriptorBuffer({set,24,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,irradianceData.buffer,irradianceData.size});
        writeShadowHistoryDescriptors(set,frame);
        if (opaqueRadiance_) {
            const auto& buffer = opaqueRadiance_->buffer(frame);
            rhi_->writeDescriptorBuffer({set,38,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,buffer.buffer,buffer.size});
        }
        if(!surfaceRadiance_)return;
        for(unsigned kind=0;kind<SurfaceRadianceCache::kAttachments;++kind)
            rhi_->writeDescriptorImage({set,38U+kind,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,surfaceRadiance_->texture(frame,kind).view,surfaceRadiance_->sampler(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        if(surfaceRadiance_->statisticsEnabled()){const auto& buffer=surfaceRadiance_->statisticsBuffer(frame);
            rhi_->writeDescriptorBuffer({set,42,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,buffer.buffer,buffer.size});}
        if(surfaceRadiance_->selectionEnabled()){const auto& buffer=surfaceRadiance_->selectionBuffer(frame);rhi_->writeDescriptorBuffer({set,43,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,buffer.buffer,buffer.size});}
    };
    const auto writeSceneImages=[this](VkDescriptorSet set,unsigned slot){
        rhi_->writeDescriptorImage({set,37,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,reflectionFallbackView_,VK_NULL_HANDLE,VK_IMAGE_LAYOUT_GENERAL});
        if(probeFieldTexture_){probeFieldTexture_->writeTexture(set,23);
            rhi_->writeDescriptorBuffer({set,33,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,probeFieldBuffer_.buffer,probeFieldBuffer_.size});}
        else rhi_->writeDescriptorImage({set,23,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,reflectionProbeTexture_->view(),reflectionProbeTexture_->sampler(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        if(irradianceClipmap_)irradianceClipmap_->writeTextures(set,32);
        rhi_->writeDescriptorImage({set,9,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,shadowImageView_,VK_NULL_HANDLE,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({set,28,VK_DESCRIPTOR_TYPE_SAMPLER,VK_NULL_HANDLE,shadowSampler_,VK_IMAGE_LAYOUT_UNDEFINED});
        if(objectShadowPrepared_){
            rhi_->writeDescriptorImage({set,29,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                objectShadowAtlas_->view()?objectShadowAtlas_->view():shadowImageView_,VK_NULL_HANDLE,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
            writeReferenceMaterialVisibilityDescriptors(set,slot,false);
        }
    };
    if (bindlessTextures_) {
        descriptorSets_ = rhi_->allocateDescriptorSets(
            descriptorPool_,
            descriptorSetLayout_,
            static_cast<std::uint32_t>(kMaxFramesInFlight));

        // One array write per frame set: shared slots first, then the
        // per-material blocks in shader-visible order.
        std::vector<VkDescriptorImageInfo> images;
        const auto slots=static_cast<std::uint32_t>(kSharedTextureSlots + kMaterialTextureSlots * totalMaterialCount());
        images.reserve(slots);
        // Own descriptor values; the renderer retains native texture owners
        // until its host has retired all frame fences.
        ResourceIndexTable<VkDescriptorImageInfo> bindings(slots);
        const auto appendInfo = [&images,&bindings](VkDescriptorImageInfo info) {
            const auto handle=bindings.insert(std::make_shared<const VkDescriptorImageInfo>(info));
            if(handle.slot!=images.size()) throw std::logic_error("Texture block slot order changed");
            images.push_back(*bindings.acquire(handle,0).resource);
        };
        const auto appendTexture = [&appendInfo](const auto& texture) {
            VkDescriptorImageInfo info{};
            info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            info.imageView = texture.view;
            info.sampler = texture.sampler;
            appendInfo(info);
        };
        appendTexture(environmentTexture_);
        appendTexture(toonRampTexture_);
        for (const GpuMaterial& material : gpuMaterials_) {
            appendTexture(material.baseColor);
            appendTexture(material.normal);
            appendTexture(material.metallicRoughness);
            appendTexture(material.specularEmissive);
            appendTexture(material.styleMask);
            appendTexture(material.matcap);
            appendTexture(material.hairData);
            appendTexture(material.faceSdf.view!=VK_NULL_HANDLE?material.faceSdf:material.normal);
            appendTexture(material.shadowColorLut);
        }
        for (const auto& resource : additionalResources_) {
            for (const GpuMaterial& material : resource->gpuMaterials) {
                appendTexture(material.baseColor);
                appendTexture(material.normal);
                appendTexture(material.metallicRoughness);
                appendTexture(material.specularEmissive);
                appendTexture(material.styleMask);
                appendTexture(material.matcap);
                appendTexture(material.hairData);
                appendTexture(material.faceSdf.view!=VK_NULL_HANDLE?material.faceSdf:material.normal);
                appendTexture(material.shadowColorLut);
            }
        }

        for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame) {
            rhi::DescriptorBufferWrite uniformWrite{};
            uniformWrite.set = descriptorSets_[frame];
            writeSceneImages(uniformWrite.set,static_cast<unsigned>(frame));writeRadiance(uniformWrite.set,static_cast<unsigned>(frame));
            if(viewFog_){
                viewFog_->gpu.writeDescriptors(uniformWrite.set,static_cast<unsigned>(frame),34,35);
                rhi_->writeDescriptorImage({uniformWrite.set,36,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    snapshotMultisampling_?snapshotMultisampling_->sourceView(static_cast<unsigned>(frame),2):overlaySceneDepth_[frame].view,
                    overlaySceneDepth_[frame].sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            }
            writeProjection(uniformWrite.set,0);
            rhi_->writeDescriptorBuffer({descriptorSets_[frame],27,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,materialSurfaceProfiles_.buffer,materialSurfaceProfiles_.size});
            rhi_->writeDescriptorImage({descriptorSets_[frame],26,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,gpuMaterials_[0].baseColor.view,gpuMaterials_[0].baseColor.sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorImage({descriptorSets_[frame],18,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,overlaySceneDepth_[frame].view,overlaySceneDepth_[frame].sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorImage({descriptorSets_[frame],19,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,opaqueSceneColor_[frame].view,overlaySceneDepth_[frame].sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorBuffer({descriptorSets_[frame],20,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,shadowBounds_[frame]->buffer().buffer,shadowBounds_[frame]->buffer().size});
            uniformWrite.binding = 0;
            uniformWrite.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            uniformWrite.buffer = uniformBuffers_[frame].buffer;
            uniformWrite.range = uniformBuffers_[frame].size;
            rhi_->writeDescriptorBuffer(uniformWrite);

            rhi::DescriptorImageArrayWrite arrayWrite{};
            arrayWrite.set = descriptorSets_[frame];
            arrayWrite.binding = 1;
            arrayWrite.elements = images;
            rhi_->writeDescriptorImageArray(arrayWrite);

            rhi::DescriptorBufferWrite jointWrite{};
            jointWrite.set = descriptorSets_[frame];
            jointWrite.binding = 10;
            jointWrite.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            jointWrite.buffer = jointBuffers_[frame].buffer;
            jointWrite.range = jointBuffers_[frame].size;
            rhi_->writeDescriptorBuffer(jointWrite);
            const auto& output = computeSkinningEnabled_ ? skinnedVertexBuffers_[frame] : vertexBuffer_;
            rhi_->writeDescriptorBuffer({jointWrite.set, 17, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, output.buffer, output.size});
            rhi_->writeDescriptorBuffer({jointWrite.set,21,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphTargetBuffer_.buffer,morphTargetBuffer_.size});
            rhi_->writeDescriptorBuffer({jointWrite.set,22,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphWeightBuffers_[frame].buffer,morphWeightBuffers_[frame].size});

            rhi::DescriptorBufferWrite instanceWrite{};
            instanceWrite.set = descriptorSets_[frame];
            instanceWrite.binding = 13;
            instanceWrite.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            instanceWrite.buffer = instanceBuffers_[frame].buffer;
            instanceWrite.range = static_cast<VkDeviceSize>(instanceCapacity_)
                * sizeof(InstanceGpuData);
            rhi_->writeDescriptorBuffer(instanceWrite);

            const std::array<const rhi::GpuBuffer*, 3> frameBuffers = {
                &lightBuffers_[frame],
                &clusterHeaderBuffers_[frame],
                &clusterIndexBuffers_[frame],
            };
            for (std::size_t bufferIndex = 0;
                 bufferIndex < frameBuffers.size();
                 ++bufferIndex) {
                rhi::DescriptorBufferWrite write{};
                write.set = descriptorSets_[frame];
                write.binding = 14 + static_cast<std::uint32_t>(bufferIndex);
                write.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                write.buffer = frameBuffers[bufferIndex]->buffer;
                write.range = frameBuffers[bufferIndex]->size;
                rhi_->writeDescriptorBuffer(write);
            }
        }
        return;
    }
    const std::size_t descriptorCount =
        kMaxFramesInFlight * totalMaterialCount();
    descriptorSets_ = rhi_->allocateDescriptorSets(
        descriptorPool_,
        descriptorSetLayout_,
        static_cast<std::uint32_t>(descriptorCount));

    const auto writeImage = [this](
        const std::size_t descriptorIndex,
        const std::uint32_t binding,
        const VkImageView view,
        const VkSampler sampler,
        const VkImageLayout layout) {
        rhi::DescriptorImageWrite write{};
        write.set = descriptorSets_[descriptorIndex];
        write.binding = binding;
        write.view = view;
        write.sampler = sampler;
        write.layout = layout;
        rhi_->writeDescriptorImage(write);
    };
    for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame) {
        std::size_t globalMaterial = 0;
        const auto writeMaterialSet = [&](const GpuMaterial& gpuMaterial) {
            const std::size_t descriptorIndex =
                frame * totalMaterialCount() + globalMaterial;
            ++globalMaterial;

            rhi::DescriptorBufferWrite uniformWrite{};
            uniformWrite.set = descriptorSets_[descriptorIndex];
            writeSceneImages(uniformWrite.set,static_cast<unsigned>(frame));writeRadiance(uniformWrite.set,static_cast<unsigned>(frame));
            if(viewFog_){
                viewFog_->gpu.writeDescriptors(uniformWrite.set,static_cast<unsigned>(frame),34,35);
                rhi_->writeDescriptorImage({uniformWrite.set,36,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    snapshotMultisampling_?snapshotMultisampling_->sourceView(static_cast<unsigned>(frame),2):overlaySceneDepth_[frame].view,
                    overlaySceneDepth_[frame].sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            }
            writeProjection(uniformWrite.set,globalMaterial-1);
            rhi_->writeDescriptorBuffer({descriptorSets_[descriptorIndex],27,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,materialSurfaceProfiles_.buffer,materialSurfaceProfiles_.size});
            rhi_->writeDescriptorImage({descriptorSets_[descriptorIndex],26,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,gpuMaterials_[0].baseColor.view,gpuMaterials_[0].baseColor.sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorImage({descriptorSets_[descriptorIndex],18,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,overlaySceneDepth_[frame].view,overlaySceneDepth_[frame].sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorImage({descriptorSets_[descriptorIndex],19,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,opaqueSceneColor_[frame].view,overlaySceneDepth_[frame].sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi_->writeDescriptorBuffer({descriptorSets_[descriptorIndex],20,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,shadowBounds_[frame]->buffer().buffer,shadowBounds_[frame]->buffer().size});
            uniformWrite.binding = 0;
            uniformWrite.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            uniformWrite.buffer = uniformBuffers_[frame].buffer;
            uniformWrite.range = uniformBuffers_[frame].size;
            rhi_->writeDescriptorBuffer(uniformWrite);

            writeImage(
                descriptorIndex,
                1,
                gpuMaterial.baseColor.view,
                gpuMaterial.baseColor.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                2,
                gpuMaterial.normal.view,
                gpuMaterial.normal.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                3,
                gpuMaterial.metallicRoughness.view,
                gpuMaterial.metallicRoughness.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                4,
                environmentTexture_.view,
                environmentTexture_.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                5,
                gpuMaterial.specularEmissive.view,
                gpuMaterial.specularEmissive.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                6,
                gpuMaterial.styleMask.view,
                gpuMaterial.styleMask.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                7,
                gpuMaterial.matcap.view,
                gpuMaterial.matcap.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                8,
                gpuMaterial.hairData.view,
                gpuMaterial.hairData.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                11,
                toonRampTexture_.view,
                toonRampTexture_.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            writeImage(
                descriptorIndex,
                12,
                gpuMaterial.faceSdf.view!=VK_NULL_HANDLE?gpuMaterial.faceSdf.view:gpuMaterial.normal.view,
                gpuMaterial.faceSdf.view!=VK_NULL_HANDLE?gpuMaterial.faceSdf.sampler:gpuMaterial.normal.sampler,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

            writeImage(descriptorIndex,25,gpuMaterial.shadowColorLut.view,gpuMaterial.shadowColorLut.sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

            rhi::DescriptorBufferWrite jointWrite{};
            jointWrite.set = descriptorSets_[descriptorIndex];
            jointWrite.binding = 10;
            jointWrite.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            jointWrite.buffer = jointBuffers_[frame].buffer;
            jointWrite.range = jointBuffers_[frame].size;
            rhi_->writeDescriptorBuffer(jointWrite);
            const auto& output = computeSkinningEnabled_ ? skinnedVertexBuffers_[frame] : vertexBuffer_;
            rhi_->writeDescriptorBuffer({jointWrite.set, 17, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, output.buffer, output.size});
            rhi_->writeDescriptorBuffer({jointWrite.set,21,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphTargetBuffer_.buffer,morphTargetBuffer_.size});
            rhi_->writeDescriptorBuffer({jointWrite.set,22,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,morphWeightBuffers_[frame].buffer,morphWeightBuffers_[frame].size});

            rhi::DescriptorBufferWrite instanceWrite{};
            instanceWrite.set = descriptorSets_[descriptorIndex];
            instanceWrite.binding = 13;
            instanceWrite.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            instanceWrite.buffer = instanceBuffers_[frame].buffer;
            instanceWrite.range = static_cast<VkDeviceSize>(instanceCapacity_)
                * sizeof(InstanceGpuData);
            rhi_->writeDescriptorBuffer(instanceWrite);

            const std::array<const rhi::GpuBuffer*, 3> frameBuffers = {
                &lightBuffers_[frame],
                &clusterHeaderBuffers_[frame],
                &clusterIndexBuffers_[frame],
            };
            for (std::size_t bufferIndex = 0;
                 bufferIndex < frameBuffers.size();
                 ++bufferIndex) {
                rhi::DescriptorBufferWrite write{};
                write.set = descriptorSets_[descriptorIndex];
                write.binding = 14 + static_cast<std::uint32_t>(bufferIndex);
                write.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                write.buffer = frameBuffers[bufferIndex]->buffer;
                write.range = frameBuffers[bufferIndex]->size;
                rhi_->writeDescriptorBuffer(write);
            }
        };
        for (const GpuMaterial& gpuMaterial : gpuMaterials_) {
            writeMaterialSet(gpuMaterial);
        }
        for (const auto& resource : additionalResources_) {
            for (const GpuMaterial& gpuMaterial : resource->gpuMaterials) {
                writeMaterialSet(gpuMaterial);
            }
        }
    }
}


void CharacterSceneRenderer::createGraphicsPipeline(
    const RenderContext& context) {
    // Report slow groups only at completed batch boundaries, never per draw.
    auto previousBatch = std::chrono::steady_clock::now();
    const auto progress = [&](const char* group) {
        const auto now = std::chrono::steady_clock::now();
        const auto duration = now - previousBatch;
        previousBatch = now;
        if (duration < std::chrono::seconds(1)) return;
        std::string message = std::string("Scene graphics group ") + group + " complete: "
            + std::to_string(std::chrono::duration<double, std::milli>(duration).count()) + " ms";
        if (const auto* backend = dynamic_cast<const rhi::VulkanRhi*>(rhi_)) {
            const auto usage = backend->pipelineCacheUsage();
            message += ", deviceRequests=" + std::to_string(usage.requests)
                + ", deviceHits=" + std::to_string(usage.hits)
                + ", deviceFeedback=" + std::to_string(usage.feedback);
        }
        RuntimeDiagnostics::instance().info("render", std::move(message));
    };
    if(!context.displayMaskEnabled){
        const auto requireScene=[](const LoadedAsset& asset){for(const auto& material:asset.materials)
            if(material.displayTransform!=MaterialDisplayTransform::Scene)
                throw std::invalid_argument("displayTransform linear requires a view display-mask attachment");};
        requireScene(asset_);for(const auto& resource:additionalResources_)requireScene(resource->asset);
    }
    const std::string shaderDirectory = context.shaderDirectory;
    defaultIsolationRenderPass_=context.sceneRenderPass;
    rasterizationSamples_=context.rasterizationSamples;
    prepareMaterialLightingPipelines();
    if(ellipseCoverageNeeded_&&(rasterizationSamples_!=VK_SAMPLE_COUNT_1_BIT
        ||(renderSettings_&&(renderSettings_->antiAliasing==3||renderSettings_->antiAliasing==4))))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    if(materialUvNeeded_)validateMaterialUvGradientPolicy(MaterialUvGradientPolicy::MirroredCoarseY,queryMaterialUvGradientSupport(context.physicalDevice));
    initializeComputedMaterialView(context);
    const auto mainFragmentPath=[&](std::string file,bool material=false){
        return shaderDirectory+sceneFragmentVariant(std::move(file),
            rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,material&&irradianceClipmapActive_,material&&probeFieldActive_);
    };
    const auto mainFragment=[&](std::string file,bool material=false){return azurerender::readBinaryFile(mainFragmentPath(std::move(file),material));};
    const auto hasProjectedSurface=[](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(),mesh.materials.end(),[](const AssetMaterial& material) {
            return material.outlineSurface.present&&material.outlineSurface.projectSurface;
        });
    };
    bool projectedSurface=hasProjectedSurface(asset_);
    for(const auto& resource:additionalResources_)projectedSurface|=hasProjectedSurface(resource->asset);
    referenceProjectedSurface_=projectedSurface;
    const auto meshVertexPath=[&](std::string base) {
        if(projectedSurface)base+=bindlessTextures_?"_projected_bindless":"_projected";
        if(computeSkinningEnabled_)base+="_compute";
        return shaderDirectory+"/"+base+".vert.spv";
    };
    const auto vertexCode=readReferenceVertexProgram(meshVertexPath(objectShadowPrepared_?"mesh_object":"mesh"));
    const auto materialFragmentPath=shaderDirectory+sceneFragmentVariant((objectShadowPrepared_
            ? (bindlessTextures_?"/mesh_object_bindless.frag.spv":"/mesh_object.frag.spv")
            : (bindlessTextures_?"/mesh_bindless.frag.spv":"/mesh.frag.spv")),rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,irradianceClipmapActive_,probeFieldActive_);
    const auto outlineVertexCode =
        readReferenceVertexProgram(shaderDirectory + (outlineProjectionEnabled_
            ? (computeSkinningEnabled_?(bindlessTextures_?"/outline_view_scaled_compute_bindless.vert.spv":"/outline_view_scaled_compute.vert.spv")
                :(bindlessTextures_?"/outline_view_scaled_bindless.vert.spv":"/outline_view_scaled.vert.spv"))
            : (computeSkinningEnabled_?"/outline_compute.vert.spv":"/outline.vert.spv")));
    const auto backgroundVertexCode =
        azurerender::readBinaryFile(shaderDirectory + "/background.vert.spv");
    const auto backgroundFragmentCode =
        mainFragment((bindlessTextures_
            ? "/background_bindless.frag.spv"
            : "/background.frag.spv"));
    const auto shadowVertexCode =
        azurerender::readBinaryFile(shaderDirectory + (computeSkinningEnabled_
            ? "/shadow_compute.vert.spv"
            : "/shadow.vert.spv"));
    const VkShaderModule vertexModule = rhi_->createShaderModule(vertexCode);
    const VkShaderModule fragmentModule = createMaterialShaderModule(materialFragmentPath);
    const VkShaderModule outlineVertexModule =
        rhi_->createShaderModule(outlineVertexCode);
    const VkShaderModule outlineFragmentModule =
        createUvShaderModule(mainFragmentPath(outlineProjectionEnabled_?(bindlessTextures_?"/outline_view_scaled_bindless.frag.spv":"/outline_view_scaled.frag.spv"):"/outline.frag.spv"));
    const VkShaderModule backgroundVertexModule =
        rhi_->createShaderModule(backgroundVertexCode);
    const VkShaderModule backgroundFragmentModule =
        rhi_->createShaderModule(backgroundFragmentCode);
    const VkShaderModule shadowVertexModule =
        rhi_->createShaderModule(shadowVertexCode);
    const VkShaderModule shadowFragmentModule =
        createUvShaderModule(shaderDirectory+(bindlessTextures_?"/shadow_bindless.frag.spv":"/shadow.frag.spv"));

    try {
        const rhi::PushConstantRangeDesc pushConstants{
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            sizeof(MaterialPushConstants) + sizeof(MorphPushConstants)
                + sizeof(std::uint32_t),
        };
        pipelineLayout_ =
            rhi_->createPipelineLayout(descriptorSetLayout_, &pushConstants);

        // Full material vertex layout shared by the main-pass pipelines.
        const std::vector<rhi::VertexAttributeDesc> materialAttributes = {
            {0,
             VK_FORMAT_R32G32B32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, position))},
            {1,
             VK_FORMAT_R32G32B32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, normal))},
            {2,
             VK_FORMAT_R32G32B32A32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, tangent))},
            {3,
             VK_FORMAT_R32G32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, texcoord))},
            {4,
             VK_FORMAT_R32G32B32A32_UINT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, joints))},
            {5,
             VK_FORMAT_R32G32B32A32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, weights))},
            {6,
             VK_FORMAT_R32G32B32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, morph0))},
            {7,
             VK_FORMAT_R32G32B32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, morph1))},
            {8, VK_FORMAT_R32_SFLOAT,
             static_cast<std::uint32_t>(offsetof(AssetVertex, browMask))},
            {9,VK_FORMAT_R32G32B32A32_SFLOAT,0,1},
        };
        const std::vector<rhi::VertexAttributeDesc> shadowAttributes = {
            materialAttributes[0],
            materialAttributes[3],
            materialAttributes[4],
            materialAttributes[5],
            materialAttributes[6],
            materialAttributes[7],
        };
        std::vector<rhi::VertexAttributeDesc> outlineAttributes = {
            materialAttributes[0],
            materialAttributes[1],
            materialAttributes[4],
            materialAttributes[5],
            materialAttributes[6],
            materialAttributes[7],
        };

        if(outlineProjectionEnabled_) {
            outlineAttributes.push_back(materialAttributes[2]);outlineAttributes.push_back(materialAttributes[3]);
        }
        rhi::GraphicsPipelineDesc materialDesc{};
        materialDesc.vertexShader = vertexModule;
        materialDesc.fragmentShader = fragmentModule;
        materialDesc.vertexBindings={{0,static_cast<std::uint32_t>(sizeof(AssetVertex)),VK_VERTEX_INPUT_RATE_VERTEX},
            {1,0,VK_VERTEX_INPUT_RATE_VERTEX}};
        materialDesc.vertexAttributes = materialAttributes;
        materialDesc.colorAttachmentCount = sceneColorAttachmentCount(context);
        materialDesc.colorWriteMasks.assign(materialDesc.colorAttachmentCount,0xf);
        if(context.displayMaskEnabled)materialDesc.colorWriteMasks[2]=VK_COLOR_COMPONENT_R_BIT;
        materialDesc.renderPass = context.sceneRenderPass;
        materialDesc.rasterizationSamples=context.rasterizationSamples;materialDesc.minSampleShading=context.rasterizationSamples==VK_SAMPLE_COUNT_4_BIT?1.F:0.F;
        materialDesc.layout = pipelineLayout_;
        // The Vulkan lens flips Y and uses a positive-height viewport.
        // glTF outward CCW faces remain CCW in framebuffer coordinates.
        materialDesc.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        materialDesc.depthTest = context.depthTestEnabled;

        materialDesc.cullMode = context.faceCullingEnabled ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
        materialDesc.alphaBlend = false;
        materialDesc.depthWrite = true;
        using FacingFamily = std::pair<std::array<VkPipeline, 4>*, const rhi::GraphicsPipelineDesc*>;
        const auto createFacingFamilies = [&](std::initializer_list<FacingFamily> families) {
            bool parallel = false;
#if !defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS) && !defined(AZURE_DEFAULT_ISOLATION_VARIANTS)
            parallel = context.preparationWorkers != nullptr
                && dynamic_cast<rhi::VulkanRhi*>(rhi_) && !materialUvNeeded_
                && !independentCoverageNeeded_ && !lightingBlendNeeded_ && !lightingFallbackNeeded_
                && !materialDepthPoliciesNeeded_[1] && !materialDepthPoliciesNeeded_[2] && !materialDepthPoliciesNeeded_[3];
#endif
            std::vector<RecordingWorkerPool::Task> tasks;
            // Interleave distinct fragment programs. A driver can serialize
            // different facing variants while compiling their common shader.
            for (unsigned facing = 0; facing < 4; ++facing) {
                for (const auto& [pipelines, base] : families) {
                    auto desc = *base;
                    desc.frontFace = (facing & 1U) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                    desc.cullMode = facing >= 2 || !context.faceCullingEnabled ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                    if (parallel) {
                        tasks.emplace_back([this, output = &(*pipelines)[facing], desc = std::move(desc)](std::size_t) {
                            *output = rhi_->createGraphicsPipeline(desc);
                        });
                    } else {
                        (*pipelines)[facing] = createMaterialGraphicsPipeline(desc);
                    }
                }
            }
            if (!tasks.empty()) context.preparationWorkers->runWithCaller(std::move(tasks));
        };
        const auto createFacingPipelines = [&](std::array<VkPipeline, 4>& pipelines, const rhi::GraphicsPipelineDesc& base) {
            createFacingFamilies({{&pipelines, &base}});
        };
        const auto integralBase=materialDesc;
        auto depthModule=createMaterialShaderModule(shaderDirectory+sceneFragmentVariant((objectShadowPrepared_?(bindlessTextures_?"/character_snapshot_object_bindless.frag.spv":"/character_snapshot_object.frag.spv"):(bindlessTextures_?"/character_snapshot_bindless.frag.spv":"/character_snapshot.frag.spv")),rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,irradianceClipmapActive_,probeFieldActive_));
        auto depthDesc=materialDesc;depthDesc.fragmentShader=depthModule;depthDesc.renderPass=snapshotPass();
        depthDesc.colorAttachmentCount=snapshotColorAttachmentCount();
        depthDesc.colorWriteMasks.assign(depthDesc.colorAttachmentCount,0);depthDesc.colorWriteMasks[0]=0xf;depthDesc.colorWriteMasks[1]=0xf;
        if(singlePassOpaquePrepared_){depthDesc.colorWriteMasks[2]=0xf;depthDesc.colorWriteMasks[3]=0xf;depthDesc.colorWriteMasks[4]=0xf;}
        try {
            createFacingFamilies({{&opaquePipelines_, &materialDesc}, {&overlayDepthPipelines_, &depthDesc}});
            progress("opaque");
            initializeMaterialClassPipelines(context, integralBase, depthDesc, meshVertexPath(objectShadowPrepared_ ? "mesh_object" : "mesh"));
            initializeSurfaceOverlayPipelines(integralBase, depthDesc);
        } catch (...) {
            destroyMaterialShaderModule(depthModule);
            throw;
        }
        destroyMaterialShaderModule(depthModule);
        progress("materialClasses");
        const auto simpleDepthModule=createUvShaderModule(mainFragmentPath(bindlessTextures_
            ?"/character_snapshot_depth_bindless.frag.spv":"/character_snapshot_depth.frag.spv"));
        VkShaderModule simpleDepthVertex=VK_NULL_HANDLE;
        try{
            simpleDepthVertex=rhi_->createShaderModule(readReferenceVertexProgram(meshVertexPath("character_snapshot_depth")));
            auto desc=depthDesc;desc.vertexShader=simpleDepthVertex;desc.fragmentShader=simpleDepthModule;desc.colorWriteMasks.assign(desc.colorAttachmentCount,0);desc.colorWriteMasks[1]=VK_COLOR_COMPONENT_R_BIT;
            // Snapshot-depth vertices consume the mesh stream without vertex colors.
            desc.vertexAttributes.pop_back();desc.vertexBindings.resize(1);
            if(referenceSceneDepth_){
                createReferenceDepthPipelines(desc,context,false);
                if(referenceSceneDepth_->visibilityInputs())createReferenceDepthPipelines(desc,context,true);
            }
            for(unsigned facing=0;facing<3;++facing){
                desc.frontFace=facing==1?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
                desc.cullMode=facing==2?VK_CULL_MODE_NONE:context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
                snapshotDepthOnlyPipelines_[facing]=createMaterialUvGraphicsPipeline(desc);
                if(independentCoverageNeeded_)snapshotCoveragePipelines_[facing]=createCoverageGraphicsPipeline(desc,
                    shaderDirectory+sceneFragmentVariant(bindlessTextures_?"/character_snapshot_depth_bindless.frag.spv":"/character_snapshot_depth.frag.spv",
                        rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,false));
                // Only prefill is biased; strict LESS color keeps coplanar draw order.
                auto prefill=desc;prefill.colorWriteMasks.assign(prefill.colorAttachmentCount,0);prefill.depthBias=true;
                prefill.depthBiasConstant=1.F;prefill.depthBiasSlope=0.F;
                snapshotPrefillPipelines_[facing]=createMaterialUvGraphicsPipeline(prefill);
                if(rasterizationSamples_==VK_SAMPLE_COUNT_1_BIT){auto covered=prefill;covered.fragmentShader=VK_NULL_HANDLE;
                    snapshotCoveredPrefillPipelines_[facing]=createMaterialUvGraphicsPipeline(covered);}
                prefill.renderPass=context.sceneRenderPass;
                prefill.colorAttachmentCount=sceneColorAttachmentCount(context);
                prefill.colorWriteMasks.assign(prefill.colorAttachmentCount,0);
                mainPrefillPipelines_[facing]=createMaterialUvGraphicsPipeline(prefill);
                if(rasterizationSamples_==VK_SAMPLE_COUNT_1_BIT){auto covered=prefill;covered.fragmentShader=VK_NULL_HANDLE;
                    mainCoveredPrefillPipelines_[facing]=createMaterialUvGraphicsPipeline(covered);}
            }
        }catch(...){if(simpleDepthVertex)destroyUvShaderModule(simpleDepthVertex);destroyUvShaderModule(simpleDepthModule);throw;}
        destroyUvShaderModule(simpleDepthVertex);destroyUvShaderModule(simpleDepthModule);

        materialDesc.cullMode = context.faceCullingEnabled ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
        materialDesc.alphaBlend = true;
        materialDesc.depthWrite = false;
        bool missingStencilTarget = false;
        const auto prepareStencil = [&](const LoadedAsset& mesh) {
            const auto& pass = context.scenePassDescription;
            const bool supported = pass && pass->depthAttachment >= 0 && pass->attachments.at(pass->depthAttachment).clearStencil;
            for (const auto& material : mesh.materials) {
                const auto& state = material.materialStencil;
                if (!state.enabled) continue;
                if (!supported) {
                    missingStencilTarget = true;
                    continue;
                }
                const auto& layers = material.unlitTextureLayers;
                const bool additive = layers.present && layers.composite == UnlitTextureLayers::Composite::Additive;
                const bool vertexColor = layers.useVertexColor && !mesh.vertexColors.empty();
                const auto duplicate = std::any_of(orderedStencilPipelines_.begin(), orderedStencilPipelines_.end(),
                    [&](const auto& entry) { return entry.state == state && entry.additive == additive && entry.vertexColor == vertexColor; });
                if (duplicate) continue;
                if (orderedStencilPipelines_.size() >= 32) throw std::runtime_error("Material stencil pipeline budget exceeded");
                auto& entry = orderedStencilPipelines_.emplace_back(OrderedStencilPipelines{state, additive, vertexColor});
                constexpr std::array compares{VK_COMPARE_OP_NEVER,VK_COMPARE_OP_LESS,VK_COMPARE_OP_EQUAL,VK_COMPARE_OP_LESS_OR_EQUAL,
                    VK_COMPARE_OP_GREATER,VK_COMPARE_OP_NOT_EQUAL,VK_COMPARE_OP_GREATER_OR_EQUAL,VK_COMPARE_OP_ALWAYS};
                constexpr std::array operations{VK_STENCIL_OP_KEEP,VK_STENCIL_OP_ZERO,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_INCREMENT_AND_CLAMP,
                    VK_STENCIL_OP_DECREMENT_AND_CLAMP,VK_STENCIL_OP_INVERT,VK_STENCIL_OP_INCREMENT_AND_WRAP,VK_STENCIL_OP_DECREMENT_AND_WRAP};
                constexpr std::array depths{VK_COMPARE_OP_LESS,VK_COMPARE_OP_LESS_OR_EQUAL,VK_COMPARE_OP_ALWAYS};
                auto pipeline = materialDesc;
                pipeline.stencil = VkStencilOpState{operations.at(static_cast<unsigned>(state.fail)),
                    operations.at(static_cast<unsigned>(state.pass)),operations.at(static_cast<unsigned>(state.depthFail)),
                    compares.at(static_cast<unsigned>(state.compare)),state.readMask,state.writeMask,state.reference};
                pipeline.depthTest = true;
                pipeline.depthWrite = state.depthWrite;
                pipeline.depthCompare = depths.at(static_cast<unsigned>(state.depthCompare));
                if (additive) pipeline.primaryColorBlend = rhi::PrimaryColorBlend::Additive;
                if (vertexColor) pipeline.vertexBindings[1].stride = sizeof(std::array<float,4>);
                createFacingPipelines(entry.facing, pipeline);
            }
        };
        prepareStencil(asset_);
        for (const auto& resource : additionalResources_) prepareStencil(resource->asset);
        if (missingStencilTarget)
            RuntimeDiagnostics::instance().print("render", "Material stencil draws require a depth-stencil scene target. Enable materialStencil in the project.");
        bool needsBlend = false;
        bool needsVertexColorBlend = false;
        bool needsEarlyReadOnlyBlend = false;
        bool needsEarlyLitReadOnlyBlend = false;
        std::array<std::array<std::array<bool,2>,2>,2> needsEarlyUnlitBlend{};
        std::array<bool,2> needsRefraction{};
        bool additive = false;
        bool coloredAdditive = false;
        std::optional<std::uint32_t> blendClass;
        std::uint32_t blendIntersection = UINT32_MAX, blendUnion = 0;
        const auto inspectTransparency = [&](const LoadedAsset& mesh) {
            for (const auto& material : mesh.materials) {
                const auto& layers = material.unlitTextureLayers;
                const bool vertexColor = layers.useVertexColor && !mesh.vertexColors.empty();
                const bool materialAdditive = layers.present && layers.composite == UnlitTextureLayers::Composite::Additive;
                additive |= materialAdditive;
                coloredAdditive |= materialAdditive && vertexColor;
                if (material.alphaMode != AssetAlphaMode::Blend) continue;
                needsEarlyReadOnlyBlend |= earlyReadOnlyBlendMaterial(material);
                needsEarlyLitReadOnlyBlend |= earlyLitReadOnlyBlendMaterial(material);
                if (earlyUnlitBlendMaterial(material)) {
                    const bool inclusiveDepth = layers.depthCompare == UnlitTextureLayers::DepthCompare::LessOrEqual;
                    needsEarlyUnlitBlend[materialAdditive][inclusiveDepth][vertexColor] = true;
                }
                if (earlyRefractionMaterial(material)) needsRefraction[material.doubleSided] = true;
                const auto type = static_cast<std::uint32_t>(material.materialClass);
                if (!blendClass) blendClass = type;
                else if (*blendClass != type) blendClass = UINT32_MAX;
                blendIntersection &= material.materialFeatures;
                blendUnion |= material.materialFeatures;
                // Hair integral uses the plain blend family as its multisample fallback.
                needsBlend |= !vertexColor || (material.materialFeatures & MaterialFeatureHairPixelIntegral) != 0;
                needsVertexColorBlend |= vertexColor;
            }
        };
        progress("depthAndStencil");
        inspectTransparency(asset_);
        for (const auto& resource : additionalResources_) inspectTransparency(resource->asset);
        auto blendDesc = materialDesc;
        const auto* vulkan = dynamic_cast<const rhi::VulkanRhi*>(rhi_);
        VkShaderModule strictBlendModule = VK_NULL_HANDLE;
        if ((needsBlend || needsVertexColorBlend) && vulkan && vulkan->supportsShaderFloatControls2()
            && !lightingBlendNeeded_ && !independentCoverageNeeded_ && !materialUvNeeded_) {
            // The ordinary alpha blend path must use the same 32-bit arithmetic
            // across pipeline variants and independently warmed driver caches.
            const auto code = prepareStrictFragmentShader(readBinaryFile(materialFragmentPath));
            strictBlendModule = rhi_->createShaderModule(code);
            blendDesc.fragmentShader = strictBlendModule;
            // These programs serve the loaded blend materials. Only fold common
            // asset bits; per-view sampling and per-draw opacity remain dynamic.
            const auto policy = fixedMaterialFeatures(blendIntersection, blendUnion);
            blendDesc.fragmentSpecialization = {{1, *blendClass}, {2, policy.fixedMask}, {3, policy.fixedValue}};
            RuntimeDiagnostics::instance().info("render", "Ordinary alpha blend: strict float32 arithmetic");
        }
        try {
            if (needsBlend) createFacingPipelines(blendPipelines_, blendDesc);
            if (needsVertexColorBlend) {
                auto colored = blendDesc;
                colored.vertexBindings[1].stride = sizeof(std::array<float,4>);
                createFacingPipelines(vertexColorBlendPipelines_, colored);
            }
        } catch (...) {
            if (strictBlendModule) rhi_->destroyShaderModule(strictBlendModule);
            throw;
        }
        const bool strictRefraction = strictBlendModule != VK_NULL_HANDLE;
        if (strictBlendModule) rhi_->destroyShaderModule(strictBlendModule);
        if (needsEarlyReadOnlyBlend && blendDesc.depthTest && !blendDesc.depthWrite && !blendDesc.depthBias && !blendDesc.stencil
            && blendDesc.depthCompare == VK_COMPARE_OP_LESS && blendDesc.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT) {
            const auto path = sceneFragmentVariant(materialFragmentPath, false, false, false, false, false, true);
            auto code = readBinaryFile(path);
            if (strictRefraction) code = prepareStrictFragmentShader(code);
            auto early = blendDesc;
            early.fragmentShader = rhi_->createShaderModule(code);
            try {
                for (unsigned facing = 0; facing < blendPipelines_.size(); ++facing) {
                    early.frontFace = facing & 1U ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                    early.cullMode = facing >= 2 || !context.faceCullingEnabled ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                    const auto reference = blendPipelines_[facing];
                    auto slot = std::find_if(materialDepthPipelines_.begin(), materialDepthPipelines_.end(),
                        [&](const auto& entry) { return entry.first == reference; });
                    if (slot == materialDepthPipelines_.end()) {
                        materialDepthPipelines_.emplace_back(reference, std::array<VkPipeline,7>{});
                        slot = std::prev(materialDepthPipelines_.end());
                    }
                    slot->second[0] = rhi_->createGraphicsPipeline(early);
                    if (needsRefraction[facing / 2]) {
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
            } catch (...) {
                rhi_->destroyShaderModule(early.fragmentShader);
                throw;
            }
            rhi_->destroyShaderModule(early.fragmentShader);
        }
        if (needsEarlyLitReadOnlyBlend && lightingBlendNeeded_ && blendDesc.depthTest && !blendDesc.depthWrite
            && !blendDesc.depthBias && !blendDesc.stencil && blendDesc.depthCompare == VK_COMPARE_OP_LESS
            && blendDesc.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT) {
            const auto path = sceneFragmentVariant(materialFragmentPath, false, false, false, true, false, true);
            auto earlyLit = blendDesc;
            earlyLit.fragmentSpecialization.clear();
            earlyLit.fragmentShader = rhi_->createShaderModule(readBinaryFile(path));
            try {
                for (unsigned facing = 0; facing < blendPipelines_.size(); ++facing) {
                    const auto group = std::find_if(materialLightingPipelines_.begin(), materialLightingPipelines_.end(),
                        [&](const auto& item) { return item.first == blendPipelines_[facing]; });
                    if (group == materialLightingPipelines_.end() || !group->second[0]) continue;
                    earlyLit.frontFace = facing & 1U ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                    earlyLit.cullMode = facing >= 2 || !context.faceCullingEnabled ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                    const auto reference = group->second[0];
                    auto slot = std::find_if(materialDepthPipelines_.begin(), materialDepthPipelines_.end(),
                        [&](const auto& entry) { return entry.first == reference; });
                    if (slot == materialDepthPipelines_.end()) {
                        materialDepthPipelines_.emplace_back(reference, std::array<VkPipeline,7>{});
                        slot = std::prev(materialDepthPipelines_.end());
                    }
                    slot->second[0] = rhi_->createGraphicsPipeline(earlyLit);
                }
            } catch (...) {
                rhi_->destroyShaderModule(earlyLit.fragmentShader);
                throw;
            }
            rhi_->destroyShaderModule(earlyLit.fragmentShader);
        }
        if (blendDesc.depthTest && !blendDesc.depthWrite && !blendDesc.depthBias && !blendDesc.stencil
            && blendDesc.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT) {
            bool anyUnlitEarly = false;
            for (unsigned add = 0; add < 2; ++add)
                for (unsigned inc = 0; inc < 2; ++inc)
                    for (unsigned vc = 0; vc < 2; ++vc)
                        anyUnlitEarly |= needsEarlyUnlitBlend[add][inc][vc];
            if (anyUnlitEarly) {
                const auto unlitEarlyModule = rhi_->createShaderModule(readBinaryFile(shaderDirectory +
                    (bindlessTextures_ ? "/unlit_blend_early_bindless.frag.spv" : "/unlit_blend_early.frag.spv")));
                try {
                    for (unsigned add = 0; add < 2; ++add) {
                        for (unsigned inc = 0; inc < 2; ++inc) {
                            for (unsigned vc = 0; vc < 2; ++vc) {
                                if (!needsEarlyUnlitBlend[add][inc][vc]) continue;
                                auto desc = materialDesc;
                                desc.fragmentShader = unlitEarlyModule;
                                desc.depthCompare = inc ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
                                if (add) {
                                    desc.primaryColorBlend = rhi::PrimaryColorBlend::Additive;
                                    if (context.displayMaskEnabled) {
                                        desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0xf);
                                        desc.colorWriteMasks[2] = 0;
                                    }
                                }
                                if (vc) desc.vertexBindings[1].stride = sizeof(std::array<float,4>);
                                for (unsigned facing = 0; facing < 4; ++facing) {
                                    desc.frontFace = (facing & 1U) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                                    desc.cullMode = facing >= 2 || !context.faceCullingEnabled ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                                    unlitBlendEarlyPipelines_[add][inc][vc][facing] = rhi_->createGraphicsPipeline(desc);
                                }
                            }
                        }
                    }
                } catch (...) {
                    rhi_->destroyShaderModule(unlitEarlyModule);
                    throw;
                }
                rhi_->destroyShaderModule(unlitEarlyModule);
            }
        }
        if(projectedHistoryLayerPass_){
            std::array<std::array<bool,2>,2> needed{};
            const auto inspect=[&](const LoadedAsset& asset){
                for(const auto& material:asset.materials)if(projectedHistoryOverlay(material)){
                    const auto& layers=material.unlitTextureLayers;
                    needed[layers.depthCompare==UnlitTextureLayers::DepthCompare::LessOrEqual]
                        [layers.useVertexColor&&!asset.vertexColors.empty()]=true;
                }
            };
            inspect(asset_);for(const auto& resource:additionalResources_)inspect(resource->asset);
            const auto shader=rhi_->createShaderModule(readBinaryFile(shaderDirectory+
                (bindlessTextures_?"/character_projected_history_bindless.frag.spv":"/character_projected_history.frag.spv")));
            try{
                auto layer=materialDesc;layer.fragmentShader=shader;layer.renderPass=projectedHistoryLayerPass_;
                layer.colorAttachmentCount=1;layer.colorWriteMasks={0xf};layer.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
                layer.minSampleShading=0.F;
                for(unsigned depth=0;depth<2;++depth)for(unsigned color=0;color<2;++color)if(needed[depth][color]){
                    layer.depthCompare=depth?VK_COMPARE_OP_LESS_OR_EQUAL:VK_COMPARE_OP_LESS;
                    layer.vertexBindings[1].stride=color?sizeof(std::array<float,4>):0;
                    for(unsigned facing=0;facing<4;++facing){
                        layer.frontFace=(facing&1U)?VK_FRONT_FACE_CLOCKWISE:VK_FRONT_FACE_COUNTER_CLOCKWISE;
                        layer.cullMode=facing>=2||!context.faceCullingEnabled?VK_CULL_MODE_NONE:VK_CULL_MODE_BACK_BIT;
                        projectedHistoryLayerPipelines_[depth][color][facing]=rhi_->createGraphicsPipeline(layer);
                    }
                }
            }catch(...){rhi_->destroyShaderModule(shader);throw;}
            rhi_->destroyShaderModule(shader);
        }
        if(additive){auto composed=materialDesc;composed.primaryColorBlend=rhi::PrimaryColorBlend::Additive;
            if(context.displayMaskEnabled){composed.colorWriteMasks.assign(composed.colorAttachmentCount,0xf);composed.colorWriteMasks[2]=0;}
            createFacingPipelines(additiveBlendPipelines_,composed);
            if(coloredAdditive){composed.vertexBindings[1].stride=sizeof(std::array<float,4>);
                createFacingPipelines(vertexColorAdditiveBlendPipelines_,composed);}}
        progress("transparency");
        if(viewFog_)viewFog_->initializePipelines(*this,context,materialDesc,bindlessTextures_,computeSkinningEnabled_,asset_,additionalResources_);
        materialDesc.cullMode=VK_CULL_MODE_NONE;
        initializeHairIntegralPipelines(context,integralBase);
        bool needsMultiply = false;
        bool needsSceneTint = false;
        const auto inspectComposites = [&](const LoadedAsset& asset) {
            for (const auto& material : asset.materials) {
                needsMultiply |= (material.materialFeatures & MaterialFeatureMultiplyComposite) != 0;
                needsSceneTint |= (material.materialFeatures & MaterialFeatureSceneTint) != 0;
            }
        };
        inspectComposites(asset_);
        for (const auto& resource : additionalResources_) inspectComposites(resource->asset);
        const auto hasMultiplyDepth=[](const LoadedAsset& asset) {
            return std::any_of(asset.materials.begin(),asset.materials.end(),[](const AssetMaterial& material) {
                return material.multiplyDepthPrepass;
            });
        };
        const bool multiplyDepthEnabled=hasMultiplyDepth(asset_)
            ||std::any_of(additionalResources_.begin(),additionalResources_.end(),
                [&](const auto& resource){return hasMultiplyDepth(resource->asset);});
        if (needsMultiply || (context.depthTestEnabled && multiplyDepthEnabled)) {
            auto multiplyDesc = materialDesc;
            multiplyDesc.primaryColorBlend = rhi::PrimaryColorBlend::Multiply;
            multiplyDesc.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
            multiplyDesc.cullMode = context.faceCullingEnabled ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
            if (needsMultiply) createFacingPipelines(multiplyPipelines_, multiplyDesc);
            if (context.depthTestEnabled && multiplyDepthEnabled) {
                auto prepass = multiplyDesc;
                prepass.depthWrite = true;
                prepass.colorWriteMasks.assign(prepass.colorAttachmentCount, 0);
                createFacingPipelines(multiplyDepthPipelines_, prepass);
            }
        }
        if (needsSceneTint) {
            auto tintDesc = materialDesc;
            for (unsigned mirrored = 0; mirrored < 2; ++mirrored) {
                tintDesc.frontFace = mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                sceneTintPipelines_[mirrored] = createMaterialGraphicsPipeline(tintDesc);
            }
        }

        const auto maskModule=createUvShaderModule(mainFragmentPath((bindlessTextures_?"/outline_mask_bindless.frag.spv":"/outline_mask.frag.spv")));
        VkShaderModule maskVertex=VK_NULL_HANDLE;
        try {
            maskVertex=createUvShaderModule(shaderDirectory_+(computeSkinningEnabled_?"/outline_mask_compute.vert.spv":"/outline_mask.vert.spv"));
            auto maskDesc=materialDesc;maskDesc.fragmentShader=maskModule;maskDesc.renderPass=outlineMaskPass_;
            maskDesc.vertexShader=maskVertex;
            maskDesc.vertexAttributes.pop_back();maskDesc.vertexBindings.resize(1);
            maskDesc.colorAttachmentCount=1;maskDesc.depthTest=false;maskDesc.depthWrite=false;maskDesc.alphaBlend=false;
            maskDesc.colorWriteMasks.assign(1,0xf);
            maskDesc.cullMode=context.faceCullingEnabled?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_NONE;
            maskDesc.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
            outlineMaskPipeline_=createMaterialUvGraphicsPipeline(maskDesc);
            const auto coverageMaskPath=shaderDirectory+sceneFragmentVariant(bindlessTextures_?"/outline_mask_bindless.frag.spv":"/outline_mask.frag.spv",rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,false);
            if(independentCoverageNeeded_)outlineMaskCoveragePipelines_[0]=createCoverageGraphicsPipeline(maskDesc,coverageMaskPath);
            maskDesc.frontFace=VK_FRONT_FACE_CLOCKWISE;
            outlineMaskMirroredPipeline_=createMaterialUvGraphicsPipeline(maskDesc);
            if(independentCoverageNeeded_)outlineMaskCoveragePipelines_[1]=createCoverageGraphicsPipeline(maskDesc,coverageMaskPath);
            maskDesc.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;maskDesc.cullMode=VK_CULL_MODE_NONE;
            outlineMaskDoubleSidedPipeline_=createMaterialUvGraphicsPipeline(maskDesc);
            if(independentCoverageNeeded_)outlineMaskCoveragePipelines_[2]=createCoverageGraphicsPipeline(maskDesc,coverageMaskPath);
        } catch (...) {
            if(maskVertex)destroyUvShaderModule(maskVertex);
            destroyUvShaderModule(maskModule);
            throw;
        }
        destroyUvShaderModule(maskModule);destroyUvShaderModule(maskVertex);

        rhi::GraphicsPipelineDesc outlineDesc = materialDesc;
        outlineDesc.vertexShader = outlineVertexModule;
        outlineDesc.fragmentShader = outlineFragmentModule;
        outlineDesc.vertexAttributes = outlineAttributes;
        outlineDesc.cullMode = VK_CULL_MODE_FRONT_BIT;
        outlineDesc.alphaBlend = false;
        outlineDesc.depthWrite = false;
        outlinePipeline_ = createMaterialUvGraphicsPipeline(outlineDesc);
        const auto coverageOutlinePath=shaderDirectory+sceneFragmentVariant(bindlessTextures_?"/outline_view_scaled_bindless.frag.spv":"/outline_view_scaled.frag.spv",rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,false);
        if(independentCoverageNeeded_&&outlineProjectionEnabled_)outlineCoveragePipelines_[0]=createCoverageGraphicsPipeline(outlineDesc,coverageOutlinePath);
        outlineDesc.frontFace = VK_FRONT_FACE_CLOCKWISE;
        outlineMirroredPipeline_ = createMaterialUvGraphicsPipeline(outlineDesc);
        if(independentCoverageNeeded_&&outlineProjectionEnabled_)outlineCoveragePipelines_[1]=createCoverageGraphicsPipeline(outlineDesc,coverageOutlinePath);
        if(outlineProjectionEnabled_) {
            if(referenceSceneDepth_)createReferenceOutlineDepthPipelines(outlineDesc,context);
            const auto depthModule=createUvShaderModule(mainFragmentPath(
                (bindlessTextures_?"/outline_depth_bindless.frag.spv":"/outline_depth.frag.spv")));
            try {
                auto shell=outlineDesc;shell.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
                shell.fragmentShader=depthModule;shell.renderPass=snapshotPass();
                shell.colorAttachmentCount=snapshotColorAttachmentCount();
                shell.depthTest=true;shell.depthWrite=true;shell.depthCompare=VK_COMPARE_OP_LESS;
                shell.colorWriteMasks.assign(shell.colorAttachmentCount,0);shell.colorWriteMasks[1]=VK_COLOR_COMPONENT_R_BIT;
                outlineDepthPipeline_=createMaterialUvGraphicsPipeline(shell);
                const auto coverageDepthPath=shaderDirectory+sceneFragmentVariant(bindlessTextures_?"/outline_depth_bindless.frag.spv":"/outline_depth.frag.spv",rasterizationSamples_==VK_SAMPLE_COUNT_4_BIT,false);
                if(independentCoverageNeeded_)outlineDepthCoveragePipelines_[0]=createCoverageGraphicsPipeline(shell,coverageDepthPath);
                shell.frontFace=VK_FRONT_FACE_CLOCKWISE;
                outlineDepthMirroredPipeline_=createMaterialUvGraphicsPipeline(shell);
                if(independentCoverageNeeded_)outlineDepthCoveragePipelines_[1]=createCoverageGraphicsPipeline(shell,coverageDepthPath);
            }catch(...){destroyUvShaderModule(depthModule);throw;}
            destroyUvShaderModule(depthModule);
        }

        rhi::GraphicsPipelineDesc backgroundDesc = materialDesc;
        backgroundDesc.vertexShader = backgroundVertexModule;
        backgroundDesc.fragmentShader = backgroundFragmentModule;
        backgroundDesc.vertexStride = 0;
        backgroundDesc.vertexBindings.clear();
        backgroundDesc.vertexAttributes.clear();
        backgroundDesc.cullMode = VK_CULL_MODE_NONE;
        backgroundDesc.depthTest = false;
        backgroundDesc.depthWrite = false;
        backgroundPipeline_ = createMaterialUvGraphicsPipeline(backgroundDesc);

        if(singlePassOpaquePrepared_&&opaqueSsrResolvePipelineLayout_!=VK_NULL_HANDLE){
            VkShaderModule resolveFragment=rhi_->createShaderModule(readBinaryFile(shaderDirectory+"/opaque_ssr_resolve.frag.spv"));
            try{
                rhi::GraphicsPipelineDesc resolveDesc{};
                resolveDesc.vertexShader=backgroundVertexModule;
                resolveDesc.fragmentShader=resolveFragment;
                resolveDesc.renderPass=context.sceneRenderPass;
                resolveDesc.layout=opaqueSsrResolvePipelineLayout_;
                resolveDesc.colorAttachmentCount=sceneColorAttachmentCount(context);
                resolveDesc.colorWriteMasks.assign(resolveDesc.colorAttachmentCount,0xf);
                if(context.displayMaskEnabled)resolveDesc.colorWriteMasks[2]=VK_COLOR_COMPONENT_R_BIT;
                resolveDesc.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
                resolveDesc.cullMode=VK_CULL_MODE_NONE;
                resolveDesc.depthTest=true;
                resolveDesc.depthWrite=true;
                resolveDesc.depthCompare=VK_COMPARE_OP_ALWAYS;
                resolveDesc.alphaBlend=false;
                opaqueSsrResolvePipeline_=rhi_->createGraphicsPipeline(resolveDesc);
            }catch(...){rhi_->destroyShaderModule(resolveFragment);throw;}
            rhi_->destroyShaderModule(resolveFragment);
        }

        rhi::GraphicsPipelineDesc shadowDesc = materialDesc;
        shadowDesc.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;shadowDesc.minSampleShading=0;
        shadowDesc.vertexShader = shadowVertexModule;
        shadowDesc.fragmentShader = shadowFragmentModule;
        shadowDesc.vertexAttributes = shadowAttributes;
        shadowDesc.cullMode = VK_CULL_MODE_NONE;
        shadowDesc.depthBias = true;
        shadowDesc.depthBiasConstant = 1.25F;
        shadowDesc.depthBiasSlope = 1.75F;
        shadowDesc.depthTest = true;
        shadowDesc.depthWrite = true;
        shadowDesc.alphaBlend = false;
        shadowDesc.colorAttachmentCount = 0;
        shadowDesc.colorWriteMasks.clear();
        shadowDesc.renderPass = context.shadowRenderPass;
        shadowPipeline_ = createMaterialUvGraphicsPipeline(shadowDesc);
        auto depthOnlyDesc=shadowDesc;depthOnlyDesc.fragmentShader=VK_NULL_HANDLE;
        shadowDepthOnlyPipeline_=createMaterialUvGraphicsPipeline(depthOnlyDesc);
        if(independentCoverageNeeded_)shadowCoveragePipeline_=createCoverageGraphicsPipeline(shadowDesc,
            shaderDirectory+(bindlessTextures_?"/shadow_bindless.frag.spv":"/shadow.frag.spv"));
        if(objectShadowPrepared_){
            shadowDesc.renderPass=objectShadowAtlas_->renderPass();
            shadowDesc.depthBiasConstant=8.F;shadowDesc.depthBiasSlope=0.F;
            shadowDesc.depthBiasExact=rhi_->supportsExactDepthBias();
            if(referenceObjectVisibilityRequested(context))shadowDesc.vertexSpecialization.push_back({8,VK_TRUE});
            objectShadowPipeline_=createMaterialUvGraphicsPipeline(shadowDesc);
            depthOnlyDesc=shadowDesc;depthOnlyDesc.fragmentShader=VK_NULL_HANDLE;
            objectShadowDepthOnlyPipeline_=createMaterialUvGraphicsPipeline(depthOnlyDesc);
            if(independentCoverageNeeded_)objectShadowCoveragePipeline_=createCoverageGraphicsPipeline(shadowDesc,
                shaderDirectory+(bindlessTextures_?"/shadow_bindless.frag.spv":"/shadow.frag.spv"));
        }
    } catch (...) {
        destroyUvShaderModule(shadowFragmentModule);
        destroyUvShaderModule(shadowVertexModule);
        destroyUvShaderModule(backgroundFragmentModule);
        destroyUvShaderModule(backgroundVertexModule);
        destroyUvShaderModule(outlineFragmentModule);
        destroyUvShaderModule(outlineVertexModule);
        destroyMaterialShaderModule(fragmentModule);
        destroyUvShaderModule(vertexModule);
        throw;
    }
    destroyUvShaderModule(shadowFragmentModule);
    destroyUvShaderModule(shadowVertexModule);
    destroyUvShaderModule(backgroundFragmentModule);
    destroyUvShaderModule(backgroundVertexModule);
    destroyUvShaderModule(outlineFragmentModule);
    destroyUvShaderModule(outlineVertexModule);
    destroyMaterialShaderModule(fragmentModule);
    destroyUvShaderModule(vertexModule);
    progress("remaining");
}


void CharacterSceneRenderer::destroyCoveredPrefillPipelines() {
    if(!rhi_)return;
    for(auto* pipelines:{&snapshotCoveredPrefillPipelines_,&mainCoveredPrefillPipelines_})
        for(auto& pipeline:*pipelines)if(pipeline){rhi_->destroyPipeline(pipeline);pipeline=VK_NULL_HANDLE;}
}

void CharacterSceneRenderer::destroyUnlitBlendEarlyPipelines() noexcept {
    if (!rhi_) return;
    for (auto& addGroup : unlitBlendEarlyPipelines_)
        for (auto& incGroup : addGroup)
            for (auto& vcGroup : incGroup)
                for (auto& pipeline : vcGroup) {
                    if (pipeline) rhi_->destroyPipeline(pipeline);
                    pipeline = VK_NULL_HANDLE;
                }
}

void CharacterSceneRenderer::destroyResources() {
    destroyUnlitBlendEarlyPipelines();
    destroyOrderedStencilPipelines();
    sceneTransforms_.clear();
    destroyCoveredPrefillPipelines();
    loadedResourceMeshKeys_.clear();
    cachedMeshFrameInfo_.clear();
    cachedNodeMeshKeys_.clear();
    cachedNodeOrder_.clear();
    cachedNodeVisibility_.clear();
    cachedNodeLayoutValid_ = false;
    transparentMeshCacheValid_ = false;
    transparentIndexCountByMesh_.clear();
    loadedAnimations_.clear();
    loadedBindPoses_.clear();bindPoseCachedCopies_=0;bindPoseSharedInstances_=0;
    viewFog_.reset();
    destroyMaterialLightingPipelines();
    destroyMaterialClassPipelines();
    destroyHairIntegralPipelines();
    motionPass_.reset();motionTarget_=nullptr;motionDraws_.clear();reflectionMotionDraws_.clear();motionPreviousValidObjects_=0;
    destroyOverlayDepth();
    for (auto& resources : gpuCullingFrames_) resources.reset();
    gpuCullingCapacities_.fill(0);
    if (rhi_ == nullptr) {
        return;
    }
    for (VkPipeline* pipeline : {
             &opaquePipelines_[0],
             &opaquePipelines_[1],
             &opaquePipelines_[2],&opaquePipelines_[3],
             &blendPipelines_[0],
             &blendPipelines_[1],
             &blendPipelines_[2],&blendPipelines_[3],
             &vertexColorBlendPipelines_[0],&vertexColorBlendPipelines_[1],
             &vertexColorBlendPipelines_[2],&vertexColorBlendPipelines_[3],
             &additiveBlendPipelines_[0],&additiveBlendPipelines_[1],&additiveBlendPipelines_[2],&additiveBlendPipelines_[3],
             &vertexColorAdditiveBlendPipelines_[0],&vertexColorAdditiveBlendPipelines_[1],&vertexColorAdditiveBlendPipelines_[2],&vertexColorAdditiveBlendPipelines_[3],
             &multiplyPipelines_[0],
             &multiplyPipelines_[1],
             &multiplyPipelines_[2],&multiplyPipelines_[3],
             &multiplyDepthPipelines_[0],&multiplyDepthPipelines_[1],
             &multiplyDepthPipelines_[2],&multiplyDepthPipelines_[3],
             &sceneTintPipelines_[0],&sceneTintPipelines_[1],
             &outlinePipeline_,&outlineDepthPipeline_,&outlineDepthMirroredPipeline_,
             &outlineMirroredPipeline_,
             &backgroundPipeline_,
             &opaqueSsrResolvePipeline_,
             &shadowPipeline_,
             &objectShadowPipeline_,
             &shadowDepthOnlyPipeline_,&objectShadowDepthOnlyPipeline_,
             &shadowCoveragePipeline_,&objectShadowCoveragePipeline_,
             &outlineMaskCoveragePipelines_[0],&outlineMaskCoveragePipelines_[1],&outlineMaskCoveragePipelines_[2],
             &outlineCoveragePipelines_[0],&outlineCoveragePipelines_[1],&outlineDepthCoveragePipelines_[0],&outlineDepthCoveragePipelines_[1],
             &snapshotCoveragePipelines_[0],&snapshotCoveragePipelines_[1],&snapshotCoveragePipelines_[2],
             &overlayDepthPipelines_[0],&overlayDepthPipelines_[1],&overlayDepthPipelines_[2],&overlayDepthPipelines_[3],&snapshotDepthOnlyPipelines_[0],&snapshotDepthOnlyPipelines_[1],&snapshotDepthOnlyPipelines_[2],&snapshotPrefillPipelines_[0],&snapshotPrefillPipelines_[1],&snapshotPrefillPipelines_[2],&mainPrefillPipelines_[0],&mainPrefillPipelines_[1],&mainPrefillPipelines_[2],&outlineMaskPipeline_,
             &outlineMaskMirroredPipeline_,&outlineMaskDoubleSidedPipeline_}) {
        if (*pipeline != VK_NULL_HANDLE) {
            rhi_->destroyPipeline(*pipeline);
            *pipeline = VK_NULL_HANDLE;
        }
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyPipelineLayout(pipelineLayout_);
        pipelineLayout_ = VK_NULL_HANDLE;
    }
    for(auto& bounds:shadowBounds_)bounds.reset();
    objectShadowAtlas_.reset();objectShadowPages_.clear();objectShadowPrepared_=false;objectShadowBoundViews_.fill(VK_NULL_HANDLE);
    if (descriptorPool_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorPool(descriptorPool_);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    if (descriptorSetLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorSetLayout(descriptorSetLayout_);
        descriptorSetLayout_ = VK_NULL_HANDLE;
    }
    if (skinningPipeline_ != VK_NULL_HANDLE) {
        rhi_->destroyPipeline(skinningPipeline_);
        skinningPipeline_ = VK_NULL_HANDLE;
    }
    if (skinningPipelineLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyPipelineLayout(skinningPipelineLayout_);
        skinningPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (skinningDescriptorPool_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorPool(skinningDescriptorPool_);
        skinningDescriptorPool_ = VK_NULL_HANDLE;
    }
    if (skinningDescriptorSetLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorSetLayout(skinningDescriptorSetLayout_);
        skinningDescriptorSetLayout_ = VK_NULL_HANDLE;
    }
    skinningDescriptorSets_.clear();
    for (auto& buffer : uniformBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    uniformBuffers_.clear();
    allocator_->destroyBuffer(materialSurfaceProfiles_);
    gpuTransparentSort_.reset();gpuTransparentTickets_={};gpuTransparentInstances_.clear();gpuTransparentAttempted_=false;gpuTransparentFallback_.clear();
    for (auto& buffer : jointBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    jointBuffers_.clear();
    allocator_->destroyBuffer(morphTargetBuffer_);
    for(auto& buffer:morphWeightBuffers_)allocator_->destroyBuffer(buffer);
    morphGpuMeshes_.clear();
    for (auto& buffer : oitIndexBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    oitIndexBuffers_.clear();
    for (auto& buffer : instanceBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    instanceBuffers_.clear();
    materialOriginInstances_.reset();materialOriginNodes_.clear();
    for (auto& buffer : lightBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    lightBuffers_.clear();
    for (auto& buffer : clusterHeaderBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    clusterHeaderBuffers_.clear();
    for (auto& buffer : clusterIndexBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    clusterIndexBuffers_.clear();
    for (auto& buffer : skinnedVertexBuffers_) {
        allocator_->destroyBuffer(buffer);
    }
    skinnedVertexBuffers_.clear();
    abandonSkinningOutputs();for(auto& cache:staticSkinningOutputs_)cache.reset();
    allocator_->destroyBuffer(indexBuffer_);
    allocator_->destroyBuffer(vertexBuffer_);
    allocator_->destroyBuffer(vertexColorBuffer_);allocator_->destroyBuffer(whiteVertexColorBuffer_);
    gpuMaterials_.clear();
    for (auto& resource : additionalResources_) {
        allocator_->destroyBuffer(resource->indexBuffer);
        allocator_->destroyBuffer(resource->vertexBuffer);
        allocator_->destroyBuffer(resource->vertexColorBuffer);
        for (auto& buffer : resource->skinnedVertexBuffers) {
            allocator_->destroyBuffer(buffer);
        }
        resource->skinnedVertexBuffers.clear();
        resource->gpuMaterials.clear();
    }
    additionalResources_.clear();
    outlineProjection_.reset();outlineProjectionEnabled_=false;
    materialTextureCache_.reset();
    for(auto& material:asset_.materials)for(auto& prepared:material.preparedPixels)prepared.reset();
    materialPixelPool_.reset();
    if (iblPrefilterPipeline_ != VK_NULL_HANDLE) {
        rhi_->destroyPipeline(iblPrefilterPipeline_);
        iblPrefilterPipeline_ = VK_NULL_HANDLE;
    }
    if (iblPrefilterPipelineLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyPipelineLayout(iblPrefilterPipelineLayout_);
        iblPrefilterPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (iblPrefilterPool_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorPool(iblPrefilterPool_);
        iblPrefilterPool_ = VK_NULL_HANDLE;
    }
    if (iblPrefilterSetLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyDescriptorSetLayout(iblPrefilterSetLayout_);
        iblPrefilterSetLayout_ = VK_NULL_HANDLE;
    }
    for (VkImageView view : environmentPrefilterViews_) {
        rhi_->destroyImageView(view);
    }
    environmentPrefilterViews_.clear();
    if (environmentBaseMipView_ != VK_NULL_HANDLE) {
        rhi_->destroyImageView(environmentBaseMipView_);
        environmentBaseMipView_ = VK_NULL_HANDLE;
    }
    rhi_->destroySampler(environmentTexture_.sampler);
    reflectionProbeTexture_.reset();probeFieldTexture_.reset();probeFieldActive_=false;
    allocator_->destroyBuffer(probeFieldBuffer_);probeFieldBuffer_={};
    irradianceClipmap_.reset();irradianceClipmapActive_=false;irradianceClipmapDimensions_={1,1,1};
    allocator_->destroyBuffer(irradianceBuffer_);irradianceBuffer_={};irradianceVolume_={};
    for(auto& buffer:irradianceFrameBuffers_)allocator_->destroyBuffer(buffer);
    irradianceFrameBuffers_.clear();
    irradianceFrameSelections_.clear();
    irradianceVariants_.clear();
    activeIrradianceVariant_.reset();
    rhi_->destroyImageView(environmentTexture_.view);
    allocator_->destroyImage(environmentTexture_.image);
    rhi_->destroySampler(toonRampTexture_.sampler);
    rhi_->destroyImageView(toonRampTexture_.view);
    allocator_->destroyImage(toonRampTexture_.image);
}

void CharacterSceneRenderer::destroyGraphicsPipelinesForRecreate() {
    destroyUnlitBlendEarlyPipelines();
    destroyOrderedStencilPipelines();
    destroyCoveredPrefillPipelines();
    if(viewFog_)viewFog_->releasePipelines();
    destroyMaterialLightingPipelines();
    destroyMaterialClassPipelines();
    destroyHairIntegralPipelines();
    for (VkPipeline* pipeline : {
             &opaquePipelines_[0],
             &opaquePipelines_[1],
             &opaquePipelines_[2],&opaquePipelines_[3],
             &blendPipelines_[0],
             &blendPipelines_[1],
             &blendPipelines_[2],&blendPipelines_[3],
             &vertexColorBlendPipelines_[0],&vertexColorBlendPipelines_[1],
             &vertexColorBlendPipelines_[2],&vertexColorBlendPipelines_[3],
             &additiveBlendPipelines_[0],&additiveBlendPipelines_[1],&additiveBlendPipelines_[2],&additiveBlendPipelines_[3],
             &vertexColorAdditiveBlendPipelines_[0],&vertexColorAdditiveBlendPipelines_[1],&vertexColorAdditiveBlendPipelines_[2],&vertexColorAdditiveBlendPipelines_[3],
             &multiplyPipelines_[0],
             &multiplyPipelines_[1],
             &multiplyPipelines_[2],&multiplyPipelines_[3],
             &multiplyDepthPipelines_[0],&multiplyDepthPipelines_[1],
             &multiplyDepthPipelines_[2],&multiplyDepthPipelines_[3],
             &sceneTintPipelines_[0],&sceneTintPipelines_[1],
             &outlinePipeline_,&outlineDepthPipeline_,&outlineDepthMirroredPipeline_,
             &outlineMirroredPipeline_,
             &backgroundPipeline_,
             &opaqueSsrResolvePipeline_,
             &shadowPipeline_,
             &objectShadowPipeline_,
             &shadowDepthOnlyPipeline_,&objectShadowDepthOnlyPipeline_,
             &shadowCoveragePipeline_,&objectShadowCoveragePipeline_,
             &outlineMaskCoveragePipelines_[0],&outlineMaskCoveragePipelines_[1],&outlineMaskCoveragePipelines_[2],
             &outlineCoveragePipelines_[0],&outlineCoveragePipelines_[1],&outlineDepthCoveragePipelines_[0],&outlineDepthCoveragePipelines_[1],
             &snapshotCoveragePipelines_[0],&snapshotCoveragePipelines_[1],&snapshotCoveragePipelines_[2],
             &overlayDepthPipelines_[0],&overlayDepthPipelines_[1],&overlayDepthPipelines_[2],&overlayDepthPipelines_[3],&snapshotDepthOnlyPipelines_[0],&snapshotDepthOnlyPipelines_[1],&snapshotDepthOnlyPipelines_[2],&snapshotPrefillPipelines_[0],&snapshotPrefillPipelines_[1],&snapshotPrefillPipelines_[2],&mainPrefillPipelines_[0],&mainPrefillPipelines_[1],&mainPrefillPipelines_[2],&outlineMaskPipeline_,
             &outlineMaskMirroredPipeline_,&outlineMaskDoubleSidedPipeline_}) {
        if (*pipeline != VK_NULL_HANDLE) {
            rhi_->destroyPipeline(*pipeline);
            *pipeline = VK_NULL_HANDLE;
        }
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        rhi_->destroyPipelineLayout(pipelineLayout_);
        pipelineLayout_ = VK_NULL_HANDLE;
    }
}

// ---------------------------------------------------------------------------
// Frame recording
// ---------------------------------------------------------------------------

const CharacterSceneRenderer::GridVariant* CharacterSceneRenderer::updateIrradianceVariant(std::size_t frame) {
    if(irradianceVariants_.empty())return nullptr;
    const auto index=scene_.irradianceVolume.select([&](const std::string& id){
        return std::any_of(scene_.nodes.begin(),scene_.nodes.end(),
            [&](const auto& node){return node.id==id&&node.visible;});
    });
    if(activeIrradianceVariant_!=index){
        if(activeIrradianceVariant_)++temporalSceneGeneration_;
        activeIrradianceVariant_=index;
        const auto& variants=scene_.irradianceVolume.variants;
        RuntimeDiagnostics::instance().info("render","Irradiance selection: "+
            (index==variants.size()?std::string("environment"):variants[index].activationNode));
    }
    if(index==irradianceVariants_.size())return nullptr;
    const auto& grid=irradianceVariants_.at(index);
    // Frame acquisition retires this slot before its mapped storage can change.
    auto& resident=irradianceFrameSelections_.at(frame);
    if(resident!=index){
        auto& buffer=irradianceFrameBuffers_.at(frame);
        const auto bytes=grid.rows.size()*sizeof(grid.rows[0]);
        std::memcpy(buffer.mapped,grid.rows.data(),bytes);
        allocator_->flush(buffer,0,bytes);
        resident=index;
    }
    return &grid;
}

void CharacterSceneRenderer::updateUniformBuffer(
    const SceneFrameData& frame) {
    const float deltaSeconds = frame.deltaSeconds;
    animationFrames_ = frame.animations;
    if (animationPlaying_) animationTime_ += deltaSeconds;

    const Vector3 center = {
        footPivot_[0],
        (asset_.boundsMin[1] + asset_.boundsMax[1]) * 0.5F,
        footPivot_[2],
    };
    const float largestExtent = std::max({
        asset_.boundsMax[0] - asset_.boundsMin[0],
        asset_.boundsMax[1] - asset_.boundsMin[1],
        asset_.boundsMax[2] - asset_.boundsMin[2],
    });
    const float fitScale = largestExtent > 0.0F ? 2.5F / largestExtent : 1.0F;
    const Matrix4 model = multiply(
        rotationY(rotationAngle_),
        multiply(
            uniformScale(fitScale),
            translation(-center[0], -center[1], -center[2])));
    currentModel_ = sceneWorldCoordinates_ ? scene::identityMatrix() : model;
    const Matrix4 view = characterView(*renderSettings_,cameraPosition_,cameraTarget_);
    viewMatrix_ = view;
    const float aspect =
        static_cast<float>(frame.swapchainWidth)
        / static_cast<float>(std::max(frame.swapchainHeight, 1U));
    constexpr float kPi = 3.14159265358979323846F;
    Matrix4 projection = characterProjection(*renderSettings_,aspect);
    projectionMatrix_ = projection;
    if(viewFog_){
        auto camera=renderSettings_->cameraView.value_or(CameraViewDescriptor{});
        if(!renderSettings_->cameraView){camera.position=cameraPosition_;camera.target=cameraTarget_;
            camera.fov=2.F*std::atan(1.F/std::abs(projection[5]));camera.nearPlane=renderSettings_->cameraNear;camera.farPlane=renderSettings_->cameraFar;}
        const auto& activation=scene_.viewFog.activationNode;
        const bool visible=activation.empty()||std::any_of(scene_.nodes.begin(),scene_.nodes.end(),
            [&](const auto& node){return node.id==activation&&node.visible;});
        viewFog_->update(frame.currentFrame,camera,{frame.swapchainWidth,frame.swapchainHeight},visible);
    }
    const auto* activeGrid=updateIrradianceVariant(frame.currentFrame);
    prepareTemporalFrame(frame);
    updateClusteredLighting(
        view,
        projection,
        std::max(frame.swapchainWidth, 1U),
        std::max(frame.swapchainHeight, 1U));
    viewFrustum_ =
        scene::extractFrustumPlanes(multiply(projection, view));
    const RenderSettings& settings = *renderSettings_;
    Vector3 lightDirection = settings.showcasePreset == 1
        ? normalize({0.62F, 0.68F, 0.38F})
        : normalize({0.48F, 0.82F, 0.32F});
    const auto* mainSceneLight=settings.sceneLightingEnabled
        ?scene::primaryDirectionalLight(scene_.lights,scene::DirectionalLightReceiver::Surfaces):nullptr;
    const auto* mainCharacterLight=settings.sceneLightingEnabled
        ?scene::primaryDirectionalLight(scene_.lights,scene::DirectionalLightReceiver::Characters):nullptr;
    if(mainSceneLight)lightDirection=scaleVector(mainSceneLight->shape.direction,-1.F);
    if (frame.qaLightScan&&!mainSceneLight) {
        const float angle = 2.0F * kPi * static_cast<float>(frame.capturedFrames % 120) / 119.0F;
        const auto initial = lightDirection;
        lightDirection = {std::cos(angle) * initial[0] - std::sin(angle) * initial[2],
            initial[1], std::sin(angle) * initial[0] + std::cos(angle) * initial[2]};
    }
    cascadeSplits_ = {};
    const std::vector<float> splits = computeCascadeSplits(
        settings.cameraNear, settings.shadowDistance, kShadowCascadeCount, 0.65F);
    std::copy(splits.begin(), splits.end(), cascadeSplits_.begin());
    const Vector3 cameraForward = normalize(
        subtract(cameraTarget_, cameraPosition_));
    const Vector3 worldUp = settings.cameraView?settings.cameraView->up:Vector3{0.0F, 1.0F, 0.0F};
    const Vector3 cameraRight = normalize(cross(cameraForward, worldUp));
    const Vector3 cameraUp = normalize(cross(cameraRight, cameraForward));
    // Keep conservative shadow coverage around the shared geometry projection.
    const float halfFovTangent = 1.0F / std::abs(projection[5]);
    std::array<float,4> cascadeDepthRanges{},cascadeWorldDiameters{};
    float cascadeNear = settings.cameraNear;
    for (std::size_t cascade = 0;
         cascade < kShadowCascadeCount;
         ++cascade) {
        const float cascadeFar = cascadeSplits_[cascade];
        std::array<Vector3, 8> corners{};
        std::size_t cornerIndex = 0;
        Vector3 center{};
        for (const float depth : {cascadeNear, cascadeFar}) {
            const float halfHeight = settings.cameraView&&settings.cameraView->projection==CameraProjectionKind::Orthographic?settings.cameraView->orthoHeight*.5F:depth * halfFovTangent;
            const float halfWidth = halfHeight * aspect;
            const Vector3 sliceCenter = addVectors(
                cameraPosition_, scaleVector(cameraForward, depth));
            const auto projectionShift=settings.cameraView?cameraProjectionRayOffset(*settings.cameraView,cameraRight,cameraUp,halfWidth,halfHeight):Vector3{};
            for (const float vertical : {-1.0F, 1.0F}) {
                for (const float horizontal : {-1.0F, 1.0F}) {
                    const Vector3 corner = addVectors(
                        addVectors(sliceCenter,projectionShift),
                        addVectors(
                            scaleVector(cameraRight, horizontal * halfWidth),
                            scaleVector(cameraUp, vertical * halfHeight)));
                    corners[cornerIndex++] = corner;
                    center = addVectors(center, corner);
                }
            }
        }
        center = scaleVector(
            center, 1.0F / static_cast<float>(corners.size()));
        float radius = 0.0F;
        for (const Vector3& corner : corners) {
            radius = std::max(
                radius, vectorLength(subtract(corner, center)));
        }
        radius = std::max(std::ceil(radius * 16.0F) / 16.0F, 0.25F);
        const auto depthFit = settings.characterPresentation.showcaseBackdrop
            ? CascadeDepthFit{radius * 2.0F + 0.1F, 0.1F, radius * 4.1F}
            : computeCascadeDepthFit(radius,settings.shadowDistance);
        cascadeDepthRanges[cascade]=depthFit.farPlane-depthFit.nearPlane;
        cascadeWorldDiameters[cascade]=radius*2.F;
        const Vector3 snapUp=std::abs(dot(lightDirection,worldUp))>.97F?Vector3{0,0,1}:worldUp;
        const Vector3 snapRight=normalize(cross(snapUp,lightDirection));
        const Vector3 snapVertical=normalize(cross(lightDirection,snapRight));
        const float worldTexel=2*radius/static_cast<float>(shadowCascadeResolution_);
        const float dx=std::round(dot(center,snapRight)/worldTexel)*worldTexel-dot(center,snapRight);
        const float dy=std::round(dot(center,snapVertical)/worldTexel)*worldTexel-dot(center,snapVertical);
        center=addVectors(center,addVectors(scaleVector(snapRight,dx),scaleVector(snapVertical,dy)));
        const Vector3 lightEye = addVectors(
            center, scaleVector(lightDirection, depthFit.eyeDistance));
        const Vector3 lightUp = std::abs(dot(lightDirection, worldUp)) > 0.97F
            ? Vector3{0.0F, 0.0F, 1.0F}
            : worldUp;
        const Matrix4 lightView = lookAt(lightEye, center, lightUp);
        const Matrix4 lightProjection = orthographic(
            -radius, radius, -radius, radius, depthFit.nearPlane, depthFit.farPlane);
        cascadeLightViewProjections_[cascade] =
            multiply(lightProjection, lightView);
        shadowCascadeFrusta_[cascade] = scene::extractFrustumPlanes(
            cascadeLightViewProjections_[cascade]);
        cascadeNear = cascadeFar;
    }

    UniformBufferObject uniform{};
    referenceCamera_=settings.cameraView?resolveReferenceCamera(*settings.cameraView):std::nullopt;
    uniform.referenceCamera.control[2]=0;
    if(referenceCamera_){
        if(!referenceCameraPrepared_)throw std::invalid_argument("Reference camera requires project reference programs prepared before scene loading");
        if(settings.antiAliasing==3)throw std::invalid_argument("Reference camera requires a spatial anti-aliasing mode; temporal reference motion is not prepared");
        if(settings.screenSpaceReflection.enabled||viewFog_)throw std::invalid_argument("Reference camera screen-space reflection and view-fog projection require separate qualification");
        if(referenceDepthActive()&&(!referenceSceneDepth_||rasterizationSamples_!=VK_SAMPLE_COUNT_1_BIT||settings.antiAliasing==4))
            throw std::invalid_argument("Scene reference depth requires prepared single-sample spatial attachments");
        if(referenceVisibilityActive()&&!referenceSceneDepth_->visibilityInputs())
            throw std::invalid_argument("Scene reference visibility inputs must be prepared before scene loading");
        if(referenceObjectVisibilityActive()&&!referenceObjectVisibility_)
            throw std::invalid_argument("Scene reference object visibility must be prepared before scene loading");
        uniform.referenceCamera=referenceRasterProjectionParameters(*referenceCamera_);
        uniform.referenceCamera.control[3]=referenceObjectVisibilityActive()?1U:0U;
    }
    // The actual view rotation is independent of sky projection scale.
    uniform.cameraRight={viewMatrix_[0],viewMatrix_[4],viewMatrix_[8],samplingJitter_[0]};
    uniform.cameraUp={viewMatrix_[1],viewMatrix_[5],viewMatrix_[9],samplingJitter_[1]};
    const auto& reflection=settings.screenSpaceReflection;
    const bool reflectionActive=screenSpaceReflectionActive(reflection,settings.sceneLightingEnabled,
        qaIsolationMode_,!(qaEffectMode_==5&&!qaEffectEnabled_));
    const bool reflectionComputed=screenReflectionPrepared()&&reflection.algorithm==reflectionAlgorithmRequest_
        &&(!projectedReflections_||(samplingProjectionMatrix_[11]==-1&&samplingProjectionMatrix_[15]==0&&samplingProjectionMatrix_[10]<-1&&samplingProjectionMatrix_[14]<0));
    uniform.screenReflectionWorldToClip=multiply(samplingProjectionMatrix_,viewMatrix_);
    uniform.screenReflectionTrace={reflectionActive?(reflectionComputed?2.F:1.F):0.F,reflection.maxDistance,reflection.thickness,reflection.normalBias};
    uniform.screenReflectionQuality={float(reflection.maxSteps),reflection.maxRoughness,reflection.edgeFade,reflection.strength};
    uniform.cascadeDepthRanges=cascadeDepthRanges;
    uniform.cascadeWorldDiameters=cascadeWorldDiameters;
    if(!std::isfinite(frame.timeSeconds)||std::abs(frame.timeSeconds)>std::numeric_limits<float>::max())
        throw std::invalid_argument("Invalid unlit presentation time");
    validateUnlitEffectFrame(settings.unlitEffects);
    uniform.unlitTimeExposure={static_cast<float>(frame.timeSeconds),settings.unlitEffects.exposureGain,settings.unlitEffects.saturation,0};
    uniform.unlitColorGain={settings.unlitEffects.colorGain[0],settings.unlitEffects.colorGain[1],settings.unlitEffects.colorGain[2],0};
    const float skyScale=settings.cameraView&&settings.cameraView->projection==CameraProjectionKind::Orthographic?0.F:halfFovTangent;
    uniform.skyRight={cameraRight[0]*skyScale*aspect,cameraRight[1]*skyScale*aspect,cameraRight[2]*skyScale*aspect,0};
    uniform.skyUp={cameraUp[0]*skyScale,cameraUp[1]*skyScale,cameraUp[2]*skyScale,0};
    uniform.skyForward={cameraForward[0],cameraForward[1],cameraForward[2],0};
    if(settings.cameraView){const auto shift=cameraProjectionRayOffset(*settings.cameraView,cameraRight,cameraUp,skyScale*aspect,skyScale);
        for(unsigned axis=0;axis<3;++axis)uniform.skyForward[axis]+=shift[axis];}
    uniform.skyColor={settings.sky.color[0],settings.sky.color[1],settings.sky.color[2],1};
    uniform.skyParameters={static_cast<float>(settings.sky.mode),settings.sky.intensity,settings.sky.rotationDegrees*kPi/180.F,
        settings.characterPresentation.showcaseBackdrop ? 1.F : 0.F};
    uniform.clusterLighting={settings.sceneLightingEnabled?1.F:0.F,settings.sky.intensity,settings.sky.rotationDegrees*kPi/180.F,float(settings.environmentSpecularModel)};
    uniform.cameraPosition = {
        cameraPosition_[0], cameraPosition_[1], cameraPosition_[2], 1.0F,
    };
    uniform.cameraForward = {
        cameraForward[0], cameraForward[1], cameraForward[2], 0.0F,
    };
    reflectionShadingActive_[currentFrame_]=reflectionActive;reflectionActive_[currentFrame_]=reflectionActive&&reflectionComputed;
    singlePassOpaqueActive_=singlePassOpaquePrepared_&&opaqueSsrResolvePipeline_!=VK_NULL_HANDLE
        &&settings.sceneLightingEnabled&&!referenceCamera_&&!gizmoActive_&&selectedPrimitiveIndex_<0
        &&qaIsolationMode_==0&&qaEffectMode_==0&&(!reflectionActive||reflectionComputed);
    opaqueRadianceActive_ = !singlePassOpaqueActive_ && opaqueRadiance_ && reflectionActive_[currentFrame_] && !referenceCamera_ && !gizmoActive_
        && qaIsolationMode_ == 0 && qaEffectMode_ == 0
        && std::any_of(opaqueRadianceColor_.begin(),opaqueRadianceColor_.end(),[](VkPipeline p){ return p != VK_NULL_HANDLE; });
    reflectionSettings_[currentFrame_]=reflection;
    auto& traceView=reflectionViews_[currentFrame_];traceView.projection=samplingProjectionMatrix_;traceView.worldToClip=uniform.screenReflectionWorldToClip;
    for(unsigned axis=0;axis<3;++axis){traceView.position[axis]=uniform.cameraPosition[axis];traceView.right[axis]=uniform.cameraRight[axis];
        traceView.up[axis]=uniform.cameraUp[axis];traceView.forward[axis]=uniform.cameraForward[axis];}
    uniform.clusterGrid = {
        static_cast<float>(kClusterGridX),
        static_cast<float>(kClusterGridY),
        static_cast<float>(kClusterGridZ),
        static_cast<float>(frameLights_.lights().size()),
    };
    uniform.clusterDepth = {
        settings.cameraNear,
        settings.cameraFar,
        static_cast<float>(std::max(frame.swapchainWidth, 1U)),
        static_cast<float>(std::max(frame.swapchainHeight, 1U)),
    };
    uniform.cascadeSplits = {
        cascadeSplits_[0],
        cascadeSplits_[1],
        cascadeSplits_[2],
        cascadeSplits_[3],
    };
    uniform.renderingParameters = {
        settings.outline.silhouetteWidthPixels*(settings.antiAliasing==2?2.F:1.F),
        settings.stylizedLightingEnabled
            ? settings.styleMaskStrength
            : 0.0F,
        settings.stylizedLightingEnabled
            ? settings.diffuseBandThreshold
            : -1.0F,
        settings.shadow.maximumFilterRadiusTexels,
    };
    constexpr std::array<std::array<float, 4>, 5> kShowcasePresets = {{
        {0.0F, 1.08F, 0.24F, 0.18F},
        {1.0F, 1.08F, 0.26F, 0.10F},
        {2.0F, 0.95F, 0.08F, 0.05F},
        {3.0F, 0.48F, 0.04F, 0.85F},
        {4.0F, 0.18F, 0.02F, 0.08F},
    }};
    uniform.showcaseParameters =
        kShowcasePresets[std::min<std::size_t>(
            settings.showcasePreset,
            kShowcasePresets.size() - 1)];
    uniform.qaParameters = {
        static_cast<float>(qaIsolationMode_),
        static_cast<float>(qaEffectMode_),
        qaEffectEnabled_ ? 1.0F : 0.0F,
        qaHarnessEnabled_ ? 1.0F : 0.0F,
    };
    frameCharacterLight_ = mainCharacterLight&&mainCharacterLight!=mainSceneLight
        ?scaleVector(mainCharacterLight->shape.direction,-1.F):lightDirection;
    uniform.faceLightDirection = {0, 0, -1, 0};
    uniform.faceSdfParameters = {
        faceSdfPrepared_&&settings.faceSdf.enabled ? 1.0F : 0.0F,
        settings.faceSdf.threshold,
        settings.faceSdf.softness,
        settings.faceSdf.mirrorHorizontal ? 1.0F : 0.0F,
    };
    uniform.faceSdfShadowColor = settings.faceSdf.shadowColor;
    uniform.mainLightDirection = {lightDirection[0], lightDirection[1], lightDirection[2], (frame.qaLightScan||mainSceneLight) ? 1.0F : 0.0F};
    const auto& npr=settings.nprLighting;
    uniform.nprDirectionBias={npr.ambientDirection[0],npr.ambientDirection[1],npr.ambientDirection[2],npr.directionBias};
    uniform.nprGainFloor={npr.directionGain,npr.directionFloor,npr.shadowOverride,npr.useSceneIrradiance?1.F:0.F};
    uniform.nprAmbientColor={npr.ambientColor[0],npr.ambientColor[1],npr.ambientColor[2],npr.indoorMix};
    uniform.nprComposition={npr.outdoorGain,npr.shadowAmbientGain,npr.litAmbientMix,npr.mainColorMix};
    uniform.nprMainRadiance={1,1,1,0};uniform.nprLightingParameters={npr.enabled&&settings.sceneLightingEnabled?1.F:0.F,-1,npr.ambientWeight,npr.specularFloor};
    if(mainCharacterLight){
        const auto id=stableSceneLightId(mainCharacterLight->id);const auto& lights=frameLights_.lights();
        for(std::size_t index=0;index<lights.size();++index)if(lights[index].stableId==id){
            uniform.nprLightingParameters[1]=static_cast<float>(index);
            if(lights[index].shape.receivers.characters)
                uniform.nprMainRadiance={lights[index].color[0],lights[index].color[1],lights[index].color[2],lights[index].intensity};
            break;
        }
    }
    const auto& probe=scene_.reflectionProbe;
    const auto probeLod=probe.lodMapping?probe.lodMapping->shaderParameters():std::array<float,3>{};
    uniform.probeCenter={probe.center[0],probe.center[1],probe.center[2],probeLod[0]};
    uniform.probeHalfExtents={probe.halfExtents[0],probe.halfExtents[1],probe.halfExtents[2],probeLod[1]};
    const auto projectionOrigin=probe.projectionOrigin.value_or(probe.capturePosition);
    uniform.probeCapture={projectionOrigin[0],projectionOrigin[1],projectionOrigin[2],probeLod[2]};
    uniform.probeParameters={!probe.texture.empty()?1.F:0.F,probe.intensity,probe.blendDistance,probe.boxProjection?1.F:0.F};
    const auto& gi=scene_.irradianceVolume;
    const auto& origin=activeGrid?activeGrid->origin:irradianceVolume_.origin;
    uniform.irradianceOriginSpacing={origin[0],origin[1],origin[2],activeGrid?activeGrid->spacing:irradianceVolume_.spacing};
    const auto& irradianceDimensions=activeGrid?activeGrid->dimensions:
        irradianceClipmapActive_?irradianceClipmapDimensions_:irradianceVolume_.dimensions;
    uniform.irradianceDimensionsEnabled={float(irradianceDimensions[0]),float(irradianceDimensions[1]),float(irradianceDimensions[2]),
        float(irradianceGridQueryFlags(gi.sampling.enabledFlags(gi.enabled&&(activeGrid||irradianceClipmap_||!irradianceVolume_.cells.empty())),
                                      activeGrid?activeGrid->basis:irradianceVolume_.basis))};
    uniform.irradianceParameters={gi.intensity,gi.sampling.normalOffset,gi.sampling.jitterAmplitude,gi.sampling.phase};
    auto viewCapabilities=computedMaterialViewCapabilities_;
    const auto& depthSource=overlaySceneDepth_.at(currentFrame_);
    viewCapabilities.depthAvailable=reflectionActive&&reflectionComputed&&depthSource.view!=VK_NULL_HANDLE
        &&depthSource.image.width==frame.swapchainWidth&&depthSource.image.height==frame.swapchainHeight;
    computedMaterialViewFrame_.at(currentFrame_)=computedMaterialViewEligible(viewCapabilities,
        {uniform.clusterLighting[0],uniform.qaParameters[0],uniform.qaParameters[1],uniform.qaParameters[2],uniform.screenReflectionTrace[0]});
    std::memcpy(
        uniformBuffers_[currentFrame_].mapped,
        &uniform,
        sizeof(uniform));
}

void CharacterSceneRenderer::updateClusteredLighting(
    const Matrix4& view,
    const Matrix4& projection,
    const std::uint32_t width,
    const std::uint32_t height) {
    (void)width;
    (void)height;
    std::vector<RenderLight> lights;
    lights.reserve(scene_.lights.size());
    const auto* mainSceneLight=renderSettings_->sceneLightingEnabled
        ?scene::primaryDirectionalLight(scene_.lights,scene::DirectionalLightReceiver::Surfaces):nullptr;
    for (const scene::SceneLightDesc& source : scene_.lights) {
        if (!source.enabled) {
            continue;
        }
        const Vector3 viewPosition = transformPosition(view, source.position);
        const float depth = -viewPosition[2];
        if (source.shape.type!=LightKind::Directional&&!source.shape.characterResponse.isProjectedColorBlend()
            && (depth + source.radius < renderSettings_->cameraNear || source.radius <= 0.0F)) {
            continue;
        }
        const float clipX = projection[0] * viewPosition[0]
            + projection[4] * viewPosition[1]
            + projection[8] * viewPosition[2] + projection[12];
        const float clipY = projection[1] * viewPosition[0]
            + projection[5] * viewPosition[1]
            + projection[9] * viewPosition[2] + projection[13];
        const float clipW = projection[3] * viewPosition[0]
            + projection[7] * viewPosition[1]
            + projection[11] * viewPosition[2] + projection[15];
        RenderLight light{};
        light.stableId = stableSceneLightId(source.id);
        light.position[0] = source.position[0];
        light.position[1] = source.position[1];
        light.position[2] = source.position[2];
        light.clusterPosition[0] = std::abs(clipW)>1e-6F ? clipX / clipW : 0;
        light.clusterPosition[1] = std::abs(clipW)>1e-6F ? clipY / clipW : 0;
        light.clusterPosition[2] = depth;
        light.viewSpaceBounds = true;
        light.viewPosition = {viewPosition[0],viewPosition[1],depth};
        for (std::size_t channel = 0; channel < 3; ++channel) {
            light.color[channel] = source.color[channel];
        }
        light.intensity = source.intensity;
        light.radius = source.radius;
        light.shape = source.shape;
        if(source.shape.receivers.surfaces && !source.shape.receivers.characters)
            light.clusterBox=clusterInfluenceBox(source.shape.influenceBox,view);
        light.rasterShadowCaster=mainSceneLight==&source;
        lights.push_back(light);
    }
    frameLights_.setLights(std::move(lights), kMaxSceneLights);
    const ClusterGridDesc gridDesc{
        kClusterGridX,
        kClusterGridY,
        kClusterGridZ,
        renderSettings_->cameraNear,
        renderSettings_->cameraFar,
        projection[0],
        projection[5],
        renderSettings_->cameraView && renderSettings_->cameraView->projection
            == CameraProjectionKind::Orthographic,
        renderSettings_->cameraView&&renderSettings_->cameraView->projection==CameraProjectionKind::Orthographic?projection[12]:-projection[8],
        renderSettings_->cameraView&&renderSettings_->cameraView->projection==CameraProjectionKind::Orthographic?projection[13]:-projection[9],
    };
    if(!clusteredLightGrid_)clusteredLightGrid_=std::make_unique<ClusteredLightGrid>(gridDesc);
    else if(clusteredLightGrid_->desc()!=gridDesc)clusteredLightGrid_->configure(gridDesc);
    auto& grid=*clusteredLightGrid_;
    grid.assign(frameLights_.lights());
    packedLights_ = frameLights_.gpuData();
    grid.gpuReceiverData(packedClusterHeaders_,packedClusterIndices_);
    if (!clusteredLightingReported_) {
        azurerender::RuntimeDiagnostics::instance().print(
            "render",
            "Clustered lighting: "
                + std::to_string(frameLights_.lights().size()) + " lights, "
                + std::to_string(grid.gpuIndexData().size())
                + " cluster references, "+std::to_string(packedClusterIndices_.size())+" receiver references");
        clusteredLightingReported_ = true;
    }

    rhi::GpuBuffer& lightBuffer = lightBuffers_[currentFrame_];
    std::memset(
        lightBuffer.mapped, 0, static_cast<std::size_t>(lightBuffer.size));
    if (!packedLights_.empty()) {
        std::memcpy(
            lightBuffer.mapped,
            packedLights_.data(),
            packedLights_.size() * sizeof(RenderLightGpu));
    }
    rhi::GpuBuffer& headerBuffer = clusterHeaderBuffers_[currentFrame_];
    std::memcpy(
        headerBuffer.mapped,
        packedClusterHeaders_.data(),
        packedClusterHeaders_.size()
            * sizeof(std::array<std::uint32_t, 2>));
    rhi::GpuBuffer& indexBuffer = clusterIndexBuffers_[currentFrame_];
    if (!packedClusterIndices_.empty()) {
        if (packedClusterIndices_.size()
            > indexBuffer.size / sizeof(std::uint32_t)) {
            throw std::runtime_error(
                "Cluster light index buffer capacity exceeded");
        }
        std::memcpy(
            indexBuffer.mapped,
            packedClusterIndices_.data(),
            packedClusterIndices_.size() * sizeof(std::uint32_t));
    }
}

void CharacterSceneRenderer::recordMainPass(const RenderContext& context) {
    rhi::ICommandRecorder& commands = *context.commands;
    commands.beginRenderPass(mainPassDescription(context));
    recordMainDraws(context, 0, instanceSnapshot_.get());
    commands.endRenderPass();
    if(surfaceRadiance_)surfaceRadiance_->recordStatisticsReady(commands,static_cast<unsigned>(context.currentFrame));
    recordShadowHistoryReadback(commands,static_cast<unsigned>(context.currentFrame));
    if (context.gpuTimingEnabled) {
        commands.writeTimestamp(context.timestampQueryPool, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    }
}

rhi::RenderPassBeginDesc CharacterSceneRenderer::mainPassDescription(const RenderContext& context) const {
    std::array<VkClearValue, 3> clearValues{};
    clearValues[0].color.float32[0] = 0.035F;
    clearValues[0].color.float32[1] = 0.055F;
    clearValues[0].color.float32[2] = 0.075F;
    clearValues[0].color.float32[3] = 1.0F;
    clearValues[1].depthStencil = {1.0F, 0};
    clearValues[2].color.float32[0] = 0.5F;
    clearValues[2].color.float32[1] = 0.5F;
    clearValues[2].color.float32[2] = 1.0F;
    clearValues[2].color.float32[3] = 0.0F;
    rhi::RenderPassBeginDesc renderPassInfo{};
    renderPassInfo.renderPass = mainDepthSplitActive(context)?mainDepthSplit_->colorPass():context.sceneRenderPass;
    renderPassInfo.framebuffer = context.sceneFramebuffer;
    renderPassInfo.extent = context.renderExtent;
    renderPassInfo.clearValues.assign(
        clearValues.begin(), clearValues.end());
    if(context.displayMaskEnabled){VkClearValue mask{};mask.color.float32[0]=1;renderPassInfo.clearValues.push_back(mask);}
    return renderPassInfo;
}

bool CharacterSceneRenderer::prepareGpuTransparentIndices(std::size_t total,const Vector3& forward){
    gpuTransparentInstances_.clear();std::uint64_t vertices=0;
    for(const auto& instance:sceneInstances_){
        const auto& topology=transparentTopologies_[instance.meshKey];if(topology.vertices.empty())continue;
        const auto& pose=instancePoses_.at(instance.sourceIndex);
        vertices+=topology.vertices.size();
        gpuTransparentInstances_.push_back({instance.meshKey,instance.model,pose.pose.get(),pose.jointBase,pose.morph});
    }
    if(vertices<16384||total/3<4096){gpuTransparentFallback_="below-gpu-work-threshold";return false;}
    const auto fail=[&](const std::string& reason){
        if(gpuTransparentFallback_!=reason)RuntimeDiagnostics::instance().print("render","GPU transparent preparation fallback: "+reason);
        gpuTransparentFallback_=reason;return false;};
    if(!gpuTransparentSort_&&!gpuTransparentAttempted_){
        gpuTransparentAttempted_=true;
        try{
            const auto capacity=[](std::uint64_t value,std::uint32_t maximum){
                if(value>maximum)throw std::length_error("Transparent workload exceeds GPU capacity");
                const auto requested=std::min<std::uint64_t>(maximum,value*2);std::uint32_t result=1;
                while(result<requested)result*=2;return result;};
            GpuTransparentSortLimits limits;limits.vertices=capacity(vertices,1048576);
            limits.triangles=capacity(total/3,1048576);limits.instances=capacity(gpuTransparentInstances_.size(),65536);
            limits.slots=static_cast<unsigned>(kMaxFramesInFlight);
            GpuTransparentSortShaders shaders{readBinaryFile(shaderDirectory_+"/transparent_deform.comp.spv"),
                readBinaryFile(shaderDirectory_+"/transparent_depth_keys.comp.spv"),readBinaryFile(shaderDirectory_+"/transparent_index_scatter.comp.spv"),
                readBinaryFile(shaderDirectory_+"/stable_key_sort.comp.spv")};
            std::vector<GpuTransparentSortGeometry> sources;sources.reserve(transparentTopologies_.size());
            for(std::size_t key=0;key<transparentTopologies_.size();++key){
                const auto& mesh=key==0?asset_:additionalResources_[key-1]->asset;sources.push_back({&mesh,&transparentTopologies_[key]});}
            gpuTransparentSort_=std::make_unique<GpuTransparentIndexSort>(*rhi_,sources,limits,shaders);
            RuntimeDiagnostics::instance().print("render","GPU transparent preparation initialized: bytes="+std::to_string(gpuTransparentSort_->bytes()));
        }catch(const std::exception& error){return fail(error.what());}
    }
    if(!gpuTransparentSort_)return false;
    for(std::size_t key=0;key<transparentTopologies_.size();++key){
        const auto& mesh=key==0?asset_:additionalResources_[key-1]->asset;
        if(!gpuTransparentSort_->matchesGeometry(static_cast<unsigned>(key),mesh,transparentTopologies_[key]))return fail("Transparent topology requires a source reload");
    }
    try{
        gpuTransparentTickets_[currentFrame_]=gpuTransparentSort_->prepare(static_cast<unsigned>(currentFrame_),jointBuffers_[currentFrame_],
            gpuTransparentInstances_,cameraPosition_,forward);gpuTransparentFallback_.clear();return true;
    }catch(const std::exception& error){return fail(error.what());}
}
void CharacterSceneRenderer::prepareTransparentIndices() {
    gpuTransparentTickets_[currentFrame_].reset();
    const std::size_t meshCount = additionalResources_.size() + 1;
    if (!transparentMeshCacheValid_ || transparentPrimitivesByMesh_.size() != meshCount || transparentTopologies_.size() != meshCount) {
        transparentPrimitivesByMesh_.assign(meshCount, {});
        transparentIndexCountByMesh_.assign(meshCount, 0);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = key == 0 ? asset_ : additionalResources_[key - 1]->asset;
            for (const auto& primitive : mesh.primitives)
                if (mesh.materials[primitive.materialIndex].alphaMode == AssetAlphaMode::Blend
                    && !opaqueSurfaceOverlay(mesh.materials[primitive.materialIndex])) {
                    transparentPrimitivesByMesh_[key].push_back(&primitive);
                    transparentIndexCountByMesh_[key] += primitive.indexCount;
                }
        }
        transparentTopologies_.resize(meshCount);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = key == 0 ? asset_ : additionalResources_[key - 1]->asset;
            const auto& primitives = transparentPrimitivesByMesh_[key];
            auto& topology = transparentTopologies_[key];
            bool matches = topology.prepared && topology.sourceIndices == mesh.indices.data()
                && topology.sourceIndexCount == mesh.indices.size() && topology.sourceVertexCount == mesh.vertices.size()
                && topology.primitives.size() == primitives.size();
            for (std::size_t i = 0; matches && i < primitives.size(); ++i)
                matches = topology.primitives[i].range.firstIndex == primitives[i]->firstIndex
                    && topology.primitives[i].range.indexCount == primitives[i]->indexCount;
            if (!matches) {
                std::vector<TransparentPrimitiveRange> ranges;
                ranges.reserve(primitives.size());
                for (const auto* primitive : primitives) ranges.push_back({primitive->firstIndex, primitive->indexCount});
                topology = prepareTransparentTopology(mesh.indices, mesh.vertices.size(), ranges);
            }
        }
        transparentMeshCacheValid_ = true;
    }
    transparentIndexOffsets_.assign(sceneInstances_.size(), 0);
    std::size_t total = 0;
    for (const auto& instance : sceneInstances_) {
        transparentIndexOffsets_[instance.sourceIndex] = total;
        total += transparentIndexCountByMesh_[instance.meshKey];
    }
    transparentDrawsPrepared_ = total != 0;
    if (total == 0){gpuTransparentFallback_="no-transparent-work";return;}
    const Vector3 cameraForward = normalize(subtract(cameraTarget_, cameraPosition_));
    if(prepareGpuTransparentIndices(total,cameraForward))return;
    oitIndexBuffers_.resize(kMaxFramesInFlight);
    auto& buffer = oitIndexBuffers_[currentFrame_];
    if (buffer.size < total * sizeof(std::uint32_t)) {
        allocator_->destroyBuffer(buffer);
        buffer = allocator_->createBuffer(total * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    }
    for (const auto& instance : sceneInstances_) {
        const auto& mesh = instance.meshKey == 0 ? asset_ : additionalResources_[instance.meshKey - 1]->asset;
        const auto& transparentPrimitives = transparentPrimitivesByMesh_[instance.meshKey];
        if (transparentPrimitives.empty()) continue;
        const auto& pose = instancePoses_.at(instance.sourceIndex);
        auto* output=static_cast<std::uint32_t*>(oitIndexBuffers_[currentFrame_].mapped)
            +transparentIndexOffsets_[instance.sourceIndex];
        writeSortedTransparentIndices(transparentTopologies_[instance.meshKey],[&](std::uint32_t index){
            return transformPosition(instance.model,deformedVertexPosition(mesh,index,pose.pose.get(),pose.morph));
        },cameraPosition_,cameraForward,output,transparencyScratch_,preparationWorkers_);
    }
}

void CharacterSceneRenderer::recordMainDraws(const RenderContext& context, std::uint32_t stage,
    const SceneInstanceSnapshot* snapshot, std::size_t firstTransparent, std::size_t transparentCount,
    rhi::ICommandRecorder* recordingCommands, SceneSubmissionCounters* recordingCounters,bool projectedHistoryLayer) {
    if (snapshot == nullptr) throw std::logic_error("Main recording requires an instance snapshot");
    if (firstTransparent > snapshot->visibleIndices.size())
        throw std::out_of_range("Transparent recording range");
    const auto transparentEnd = firstTransparent
        + std::min(transparentCount, snapshot->visibleIndices.size() - firstTransparent);
    rhi::ICommandRecorder& commands = recordingCommands != nullptr ? *recordingCommands : *context.commands;
    auto* counters = recordingCommands != nullptr ? recordingCounters : context.submissionCounters;

    commands.setViewport(
        static_cast<float>(context.renderExtent.width),
        static_cast<float>(context.renderExtent.height));
    commands.setScissor(context.renderExtent);

    // The global texture array serves every pipeline in this pass, so one
    // bind at the top replaces the per-primitive table switches.
    if (bindlessTextures_) {
        commands.bindDescriptorSet(
            pipelineLayout_, descriptorSets_[context.currentFrame]);
        if (counters != nullptr) {
            ++counters->descriptorSetBinds;
        }
    }

    const RenderSettings& settings = snapshot->settings;
    if (stage == 0 || stage == 1 || stage == 4) {
    if (settings.characterPresentation.backgroundEnabled) {
        commands.bindPipeline(backgroundPipeline_);
        if(counters)++counters->pipelineBinds;
        if (!bindlessTextures_) {
            const std::size_t backgroundDescriptorIndex =
                context.currentFrame * totalMaterialCount();
            commands.bindDescriptorSet(
                pipelineLayout_, descriptorSets_[backgroundDescriptorIndex]);
            if (counters != nullptr) {
                ++counters->descriptorSetBinds;
            }
        }
        commands.draw(3);
        if(counters)++counters->drawCalls;
    }

    }
    if (stage == 0 || stage == 2 || stage == 4) {
    if (snapshot->singlePassOpaqueActive) {
        recordSinglePassOpaqueResolve(context, *snapshot, commands, counters);
    } else if(settings.sceneLightingEnabled&&context.depthTestEnabled&&!mainDepthSplitActive(context))
        recordDepthCoverage(context,*snapshot,commands,DepthCoverageMode::MainPrefill,counters);
    const bool ssrComputedForFrame = reflectionActive_[snapshot->frameIndex];
    for (const std::array<std::uint32_t, 3>& span : snapshot->opaqueSpans) {
        const std::uint32_t meshKey = span[0];
        const std::uint32_t firstInstance = span[1];
        const std::uint32_t instanceCount = span[2];
        const LoadedAsset& spanMesh = meshKey == 0 ? asset_ : additionalResources_[meshKey - 1]->asset;
        if (snapshot->singlePassOpaqueActive
            && std::none_of(spanMesh.primitives.begin(), spanMesh.primitives.end(), [&](const AssetPrimitive& p) {
                return mainOnlyOpaqueMaterial(spanMesh.materials[p.materialIndex], ssrComputedForFrame);
            })) {
            continue;
        }
        const auto recordOpaquePrimitives = [&](
            const LoadedAsset& mesh,
            const std::uint32_t textureBase,
            const std::size_t globalMaterialBase) {
            for (const AssetPrimitive& primitive : mesh.primitives) {
                const auto& material = mesh.materials[primitive.materialIndex];
                if (material.alphaMode != AssetAlphaMode::Blend
                    && (!snapshot->singlePassOpaqueActive || mainOnlyOpaqueMaterial(material, ssrComputedForFrame))) {
                    drawPrimitive(
                        commands,
                        mesh,
                        primitive,
                        primitive.firstIndex,
                        instanceCount,
                        firstInstance,
                        textureBase,
                        globalMaterialBase, counters, snapshot,false,mainDepthSplitActive(context));
                }
            }
        };
        if (meshKey == 0) {
            commands.bindVertexBuffer(
                (snapshot != nullptr ? snapshot->buffers.vertices.at(meshKey) : renderVertexBuffer(meshKey, context.currentFrame).buffer), 0);
            commands.bindIndexBuffer((snapshot != nullptr ? snapshot->buffers.indices.at(meshKey) : renderIndexBuffer(meshKey).buffer), 0);
            recordOpaquePrimitives(asset_, kSharedTextureSlots, 0);
        } else {
            const AdditionalResource& resource =
                *additionalResources_[meshKey - 1];
            commands.bindVertexBuffer(
                (snapshot != nullptr ? snapshot->buffers.vertices.at(meshKey) : renderVertexBuffer(meshKey, context.currentFrame).buffer), 0);
            commands.bindIndexBuffer((snapshot != nullptr ? snapshot->buffers.indices.at(meshKey) : renderIndexBuffer(meshKey).buffer), 0);
            recordOpaquePrimitives(
                resource.asset,
                resource.textureBase,
                resource.globalMaterialBase);
        }
    }
    }
    if (stage == 0) recordOrderedStencil(*snapshot, commands, counters, true);
    if((stage==0||stage==2||stage==4)&&!snapshot->singlePassOpaqueActive)recordSurfaceOverlays(context,*snapshot,commands,false,counters);
    if(stage==0||stage==1||stage==4)recordOutlineShells(context,*snapshot,commands,snapshot->visibleSpans,OutlineShellPass::Color,counters);
    if((stage==0||stage==4)&&viewFog_){
        const auto descriptor=bindlessTextures_?context.currentFrame:context.currentFrame*totalMaterialCount();
        viewFog_->record(commands,pipelineLayout_,descriptorSets_[descriptor],counters);
    }
    if (stage == 0 || stage == 3) {
    for (std::size_t slot = firstTransparent; slot < transparentEnd; ++slot) {
        const scene::SceneInstance* instance = &snapshot->instances.at(snapshot->visibleIndices[slot]);
        const std::uint32_t firstInstance = instance->sourceIndex;
        const std::uint32_t meshKey = instance->meshKey;
        const LoadedAsset& mesh = meshKey == 0
            ? asset_
            : additionalResources_[meshKey - 1]->asset;
        const std::uint32_t textureBase = meshKey == 0
            ? kSharedTextureSlots
            : additionalResources_[meshKey - 1]->textureBase;
        const std::size_t globalMaterialBase = meshKey == 0
            ? 0
            : additionalResources_[meshKey - 1]->globalMaterialBase;
        if (meshKey == 0) {
            commands.bindVertexBuffer(
                (snapshot != nullptr ? snapshot->buffers.vertices.at(meshKey) : renderVertexBuffer(meshKey, context.currentFrame).buffer), 0);
            commands.bindIndexBuffer((snapshot != nullptr ? snapshot->buffers.indices.at(meshKey) : renderIndexBuffer(meshKey).buffer), 0);
        } else {
            commands.bindVertexBuffer(
                (snapshot != nullptr ? snapshot->buffers.vertices.at(meshKey) : renderVertexBuffer(meshKey, context.currentFrame).buffer), 0);
            commands.bindIndexBuffer((snapshot != nullptr ? snapshot->buffers.indices.at(meshKey) : renderIndexBuffer(meshKey).buffer), 0);
        }
        std::size_t oitReadIndex = snapshot->transparentOffsets.at(instance->sourceIndex);
        const auto primitiveCount = snapshot != nullptr
            ? snapshot->buffers.transparentPrimitives.at(meshKey).size() : transparentPrimitivesByMesh_[meshKey].size();
        for (std::size_t primitiveSlot = 0; primitiveSlot < primitiveCount; ++primitiveSlot) {
            const auto* primitive = snapshot != nullptr
                ? &mesh.primitives.at(snapshot->buffers.transparentPrimitives[meshKey][primitiveSlot])
                : transparentPrimitivesByMesh_[meshKey][primitiveSlot];
            const auto& material = mesh.materials[primitive->materialIndex];
            if (material.materialStencil.enabled || (projectedHistoryLayer && !projectedHistoryOverlay(material))) {
                oitReadIndex+=primitive->indexCount;
                continue;
            }
            if (snapshot->buffers.transparentIndices != VK_NULL_HANDLE) {
                const VkDeviceSize offsetBytes =
                    static_cast<VkDeviceSize>(oitReadIndex)
                    * sizeof(std::uint32_t);
                commands.bindIndexBuffer(
                    snapshot->buffers.transparentIndices,
                    offsetBytes);
            }
            drawPrimitive(
                commands,
                mesh,
                *primitive,
                0,
                1,
                firstInstance,
                textureBase,
                globalMaterialBase, counters, snapshot,false,false,projectedHistoryLayer);
            oitReadIndex += primitive->indexCount;
        }
    }
    }
    if (stage == 0) recordOrderedStencil(*snapshot, commands, counters, false);
}

void CharacterSceneRenderer::recordOrderedStencil(const SceneInstanceSnapshot& snapshot,
    rhi::ICommandRecorder& commands, SceneSubmissionCounters* counters, bool early) {
    if (orderedStencilPipelines_.empty()) return;
    struct Draw {
        std::uint16_t queue;
        std::uint32_t instance;
        const AssetPrimitive* primitive;
    };
    std::vector<Draw> draws;
    for (const auto index : snapshot.visibleIndices) {
        const auto& instance = snapshot.instances[index];
        const auto& mesh = instance.meshKey ? additionalResources_[instance.meshKey-1]->asset : asset_;
        for (const auto& primitive : mesh.primitives) {
            const auto& material = mesh.materials[primitive.materialIndex];
            if (material.materialStencil.enabled && (material.materialStencil.queue < 3000) == early)
                draws.push_back({material.materialStencil.queue, index, &primitive});
        }
    }
    std::stable_sort(draws.begin(), draws.end(), [](const auto& a, const auto& b) { return a.queue < b.queue; });
    for (const auto& draw : draws) {
        const auto& instance = snapshot.instances[draw.instance];
        const auto key = instance.meshKey;
        const auto* resource = key ? additionalResources_[key-1].get() : nullptr;
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
        commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
        drawPrimitive(commands, resource ? resource->asset : asset_, *draw.primitive, draw.primitive->firstIndex,
            1, instance.sourceIndex, resource ? resource->textureBase : kSharedTextureSlots,
            resource ? resource->globalMaterialBase : 0, counters, &snapshot);
    }
}

void CharacterSceneRenderer::destroyOrderedStencilPipelines() noexcept {
    if (rhi_) for (const auto& group : orderedStencilPipelines_)
        for (auto pipeline : group.facing) if (pipeline) rhi_->destroyPipeline(pipeline);
    orderedStencilPipelines_.clear();
}

void CharacterSceneRenderer::drawPrimitive(
    rhi::ICommandRecorder& commands,
    const LoadedAsset& mesh,
    const AssetPrimitive& primitive,
    const std::uint32_t firstIndexOffset,
    const std::uint32_t instanceCount,
    const std::uint32_t firstInstance,
    const std::uint32_t textureBase,
    const std::size_t globalMaterialBase,
    SceneSubmissionCounters* counters, const SceneInstanceSnapshot* snapshot,bool snapshotSurfaceOverlay,bool allowConservative,
    bool projectedHistoryLayer) {
    const auto recordRun = [&](const PrimitiveOpacityRun& run) {
    if (run.opacity == 0) return;
    const auto firstInstance=run.firstInstance;
    const auto instanceCount=run.instanceCount;
    const auto frameIndex = snapshot != nullptr ? snapshot->frameIndex : currentFrame_;
    const auto indirectBuffer = snapshot != nullptr ? snapshot->indirectBuffer
        : (gpuCullingFrames_[currentFrame_] ? gpuCullingFrames_[currentFrame_]->output().buffer : VK_NULL_HANDLE);
    const AssetMaterial& material = mesh.materials[primitive.materialIndex];
    if (material.showcasePlatform > 0.5F
        && !(snapshot != nullptr ? snapshot->settings : *renderSettings_).characterPresentation.platformEnabled) {
        return;
    }
    const bool blend = material.alphaMode == AssetAlphaMode::Blend;
    const auto& model = snapshot ? snapshot->instances.at(firstInstance).model : sceneInstances_.at(firstInstance).model;
    const RecordingGizmoState gizmo=snapshot? snapshot->gizmo
        :RecordingGizmoState{selectedPrimitiveIndex_,gizmoActive_,gizmoTranslation_,gizmoRotation_,gizmoScale_};
    const bool mirrored=primitiveMirroredTransform(model,gizmo,&primitive-mesh.primitives.data());
    const bool multiplyComposite=(material.materialFeatures&MaterialFeatureMultiplyComposite)!=0;
    const bool vertexColor=material.unlitTextureLayers.useVertexColor&&!mesh.vertexColors.empty();
    const bool additive=material.unlitTextureLayers.present&&material.unlitTextureLayers.composite==UnlitTextureLayers::Composite::Additive;
    const auto& transparentPipelines=additive?(vertexColor?vertexColorAdditiveBlendPipelines_:additiveBlendPipelines_)
        :(vertexColor?vertexColorBlendPipelines_:blendPipelines_);
    const auto fogPipeline=viewFog_&&blend&&material.unlitTextureLayers.fogMode==UnlitTextureLayers::FogMode::Scene
        ?viewFog_->materialPipeline(additive,vertexColor,surfaceFacingIndex(material.doubleSided,mirrored)):VK_NULL_HANDLE;
    const auto classPipeline=materialClassPipeline(material,mirrored,false,run.opacity);
    const bool surfaceOverlay=opaqueSurfaceOverlay(material);
    const auto& surfacePipelines=snapshotSurfaceOverlay?surfaceOverlaySnapshotPipelines_:surfaceOverlayPipelines_;
    const VkPipeline pipeline = surfaceOverlay?surfacePipelines[vertexColor][surfaceFacingIndex(material.doubleSided,mirrored)]:fogPipeline?fogPipeline:(material.materialFeatures&MaterialFeatureHairPixelIntegral)
        ?hairIntegralPipeline(material,mirrored,false):multiplyComposite
        ? (multiplyPipelines_[surfaceFacingIndex(material.doubleSided,mirrored)])
        : (material.materialFeatures & MaterialFeatureSceneTint) ? sceneTintPipelines_[mirrored?1:0] : blend
        ? transparentPipelines[surfaceFacingIndex(material.doubleSided,mirrored)]
        : ordinaryOpaqueMaterial(material)?ordinaryOpaquePipeline(material,mirrored,false,run.opacity)
        :classPipeline?classPipeline
        : (opaquePipelines_[surfaceFacingIndex(material.doubleSided,mirrored)]);
    const auto colorBuffer=snapshot&&!snapshot->buffers.vertexColors.empty()
        ?snapshot->buffers.vertexColors.at(snapshot->instances.at(firstInstance).meshKey):whiteVertexColorBuffer_.buffer;
    if(!snapshot&&!mesh.vertexColors.empty())throw std::logic_error("Vertex colors require immutable recording buffers");
    commands.bindVertexStream(1,colorBuffer,0);
    const bool inclusive=material.unlitTextureLayers.depthCompare==UnlitTextureLayers::DepthCompare::LessOrEqual;
    const VkPipeline unlitEarly = (!projectedHistoryLayer && !surfaceOverlay && !fogPipeline
        && rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT && qaIsolationMode_ == 0 && qaEffectMode_ == 0
        && earlyUnlitBlendMaterial(material))
        ? unlitBlendEarlyPipelines_[additive][inclusive][vertexColor][surfaceFacingIndex(material.doubleSided, mirrored)]
        : VK_NULL_HANDLE;
    auto fullPipeline=projectedHistoryLayer
        ?projectedHistoryLayerPipelines_[inclusive][vertexColor][surfaceFacingIndex(material.doubleSided,mirrored)]
        :unlitEarly ? unlitEarly
        :materialUvPipeline(material,surfaceOverlay?pipeline:materialLightingPipeline(material,pipeline));
    if (material.materialStencil.enabled) {
        const auto stencil = std::find_if(orderedStencilPipelines_.begin(), orderedStencilPipelines_.end(),
            [&](const auto& entry) { return entry.state == material.materialStencil && entry.additive == additive && entry.vertexColor == vertexColor; });
        if (stencil == orderedStencilPipelines_.end()) return;
        fullPipeline = stencil->facing[surfaceFacingIndex(material.doubleSided,mirrored)];
    }
    const auto primitiveIndex=static_cast<std::size_t>(&primitive-mesh.primitives.data());
    bool useConservative=snapshot&&allowConservative&&run.opacity==1.F&&ordinaryOpaqueMaterial(material)
        &&firstIndexOffset==primitive.firstIndex&&snapshot->buffers.conservativeIndirect!=VK_NULL_HANDLE;
    if(useConservative)for(std::uint32_t i=0;i<instanceCount;++i){
        const auto at=snapshot->buffers.conservativeOffsets.at(firstInstance+i)+primitiveIndex;
        if(snapshot->buffers.conservativeSlots.at(at)==UINT32_MAX){useConservative=false;break;}
    }
    const bool selectRadiance=useConservative&&snapshot->buffers.radianceSelectionIndirect!=VK_NULL_HANDLE&&radianceSelectionMaterial(material);
    commands.bindPipeline(selectRadiance?ordinaryRadiancePipelines_[surfaceFacingIndex(material.doubleSided,mirrored)]:fullPipeline);
    if (!bindlessTextures_) {
        const std::size_t descriptorIndex =
            frameIndex * totalMaterialCount()
            + globalMaterialBase + primitive.materialIndex;
        commands.bindDescriptorSet(
            pipelineLayout_, descriptorSets_[descriptorIndex]);
        if (counters != nullptr) {
            ++counters->descriptorSetBinds;
        }
    }
    const MaterialPushConstants materialConstants{
        material.alphaCutoff,
        static_cast<std::uint32_t>(material.alphaMode),
        material.emissiveStrength,
        material.showcasePlatform,
        material.aoColor,
        material.lamShadowColor,
        material.materialClass==AssetMaterialClass::Hair?material.hairViewParameters:material.matcapColor,
        material.hairParameters,
        material.styleParameters,
        material.featureParameters,
            static_cast<std::uint32_t>(material.materialClass),
            materialFeaturesForFrame(material),
            material.materialProfileVersion,
            static_cast<std::uint32_t>((globalMaterialBase+primitive.materialIndex)<<1U) |
            (!projectedHistoryLayer&&(snapshot != nullptr ? snapshot->gizmo.selectedPrimitive : selectedPrimitiveIndex_)
                == static_cast<std::int32_t>(
                       &primitive - mesh.primitives.data())
            ? 1U
            : 0U),
    };
    commands.pushConstants(
        pipelineLayout_,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        &materialConstants,
        sizeof(materialConstants));
    MorphPushConstants morphConstants{};
    morphConstants.nodeOpacity=run.opacity;
    const auto& drawSettings=snapshot != nullptr ? snapshot->settings : *renderSettings_;
    morphConstants.weights = drawSettings.morphWeights;
    if(material.outlineSurface.projectSurface)morphConstants.weights[1]=drawSettings.antiAliasing==2?2.F:1.F;
    if (bindlessTextures_) {
        morphConstants.textureBaseIndex =
            textureBase
            + primitive.materialIndex * kMaterialTextureSlots;
    }
    morphConstants.gizmoTransform=primitiveGizmoTransform(gizmo,&primitive-mesh.primitives.data());
    if(surfaceRadiance_||shadowHistory_){const auto first=primitive.firstIndex<=UINT32_MAX&&primitive.indexCount<=UINT32_MAX-primitive.firstIndex
        ?static_cast<std::uint32_t>(primitive.firstIndex):UINT32_MAX;std::memcpy(&morphConstants.weights[0],&first,4);}
    if (opaqueRadianceActive_ && !projectedHistoryLayer && !surfaceOverlay
        && (opaqueRadianceMaterial(material,run.opacity) || (classPipeline && reusableFabric(material,run.opacity)))) {
        std::memcpy(&morphConstants.weights[0],&firstIndexOffset,4);
        std::memcpy(&morphConstants.weights[1],&outlineMaskViewExtent_.width,4);
    }

    commands.pushConstants(
        pipelineLayout_,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        sizeof(MaterialPushConstants),
        &morphConstants,
        sizeof(morphConstants));
    std::uint32_t recordedDrawCalls = 0;
    const bool useIndirect=!blend&&indirectBuffer!=VK_NULL_HANDLE
        &&firstIndexOffset==primitive.firstIndex&&!material.nprDiffuse.rimOrigin.present;
    if(useConservative){
        const auto& buffers=snapshot->buffers;

        const auto slot=[&](std::uint32_t i){return buffers.conservativeSlots.at(buffers.conservativeOffsets.at(firstInstance+i)+primitiveIndex);};
        const auto first=slot(0),stride=instanceCount>1?slot(1)-first:1U;bool regular=stride>0;
        for(std::uint32_t i=1;regular&&i<instanceCount;++i)regular=slot(i)==std::uint64_t(first)+std::uint64_t(i)*stride;
        const auto drawRegion=[&](VkBuffer commandBuffer,VkDeviceSize base){
        if(regular&&buffers.multiDrawIndirect){
            for(std::uint32_t i=0;i<instanceCount;){const auto count=std::min(buffers.maxDrawIndirectCount,instanceCount-i);
                commands.drawIndexedIndirect(commandBuffer,base+VkDeviceSize(slot(i))*20,count,stride*20);i+=count;++recordedDrawCalls;}
        }else for(std::uint32_t i=0;i<instanceCount;++i){commands.drawIndexedIndirect(commandBuffer,base+VkDeviceSize(slot(i))*20,1,20);++recordedDrawCalls;}
        };
        if(selectRadiance){drawRegion(buffers.radianceSelectionIndirect,buffers.radianceFastOffset);commands.bindPipeline(fullPipeline);
            if(counters)++counters->pipelineBinds;}
        drawRegion(buffers.conservativeIndirect,0);
    }else if (useIndirect) {
        if (snapshot != nullptr ? snapshot->buffers.multiDrawIndirect : multiDrawIndirect_) {
            for (std::uint32_t i = 0; i < instanceCount;) {
                const auto count = std::min(snapshot != nullptr ? snapshot->buffers.maxDrawIndirectCount : maxDrawIndirectCount_, instanceCount - i);
                const auto slot = (snapshot != nullptr ? snapshot->indirectOffsets : indirectInstanceOffsets_).at(firstInstance + i) + primitiveIndex;
                commands.drawIndexedIndirect(indirectBuffer,
                    slot * sizeof(VkDrawIndexedIndirectCommand), count,
                    static_cast<std::uint32_t>(mesh.primitives.size() * sizeof(VkDrawIndexedIndirectCommand)));
                i += count;
                ++recordedDrawCalls;
            }
        } else for (std::uint32_t i = 0; i < instanceCount; ++i) {
            const auto slot = (snapshot != nullptr ? snapshot->indirectOffsets : indirectInstanceOffsets_).at(firstInstance + i) + primitiveIndex;
            commands.drawIndexedIndirect(indirectBuffer,
                slot * sizeof(VkDrawIndexedIndirectCommand), 1,
                sizeof(VkDrawIndexedIndirectCommand));
            ++recordedDrawCalls;
        }
    } else {
        const auto drawInstance=materialOriginFirstInstance(material,snapshot,firstInstance,instanceCount);
        if(!projectedHistoryLayer&&material.multiplyDepthPrepass) {
            const auto prepass=multiplyDepthPipelines_[surfaceFacingIndex(material.doubleSided,mirrored)];
            if(prepass!=VK_NULL_HANDLE) {
                commands.bindPipeline(materialUvPipeline(material,materialLightingPipeline(material,prepass)));
                commands.drawIndexed(primitive.indexCount,firstIndexOffset,instanceCount,drawInstance);
                commands.bindPipeline(fullPipeline);
                ++recordedDrawCalls;
                if(counters)counters->pipelineBinds+=2;
            }
        }
        commands.drawIndexed(primitive.indexCount,firstIndexOffset,instanceCount,drawInstance);
        ++recordedDrawCalls;
    }
    if (counters != nullptr) {
        counters->drawCalls += recordedDrawCalls;
        if (useIndirect||useConservative)
            counters->indirectDrawCalls += recordedDrawCalls;
        ++counters->pipelineBinds;
        counters->pushConstantUpdates += 2;
    }
    };
    if (snapshot != nullptr)
        forEachPrimitiveOpacityRun(snapshot->nodeWorldOpacities,primitive.nodeIndex,firstInstance,instanceCount,recordRun);
    else recordRun(PrimitiveOpacityRun{firstInstance,instanceCount,1.0F});
}

void CharacterSceneRenderer::buildSceneState() {
    state_.pickables.resize(sceneInstances_.size());
    for (std::size_t i = 0; i < sceneInstances_.size(); ++i) {
        const auto& instance = sceneInstances_[i];
        const auto* mesh = instance.meshKey == 0 ? &asset_ : &additionalResources_[instance.meshKey - 1]->asset;
        const auto* pose = instance.sourceIndex < instancePoses_.size() ? &instancePoses_[instance.sourceIndex] : nullptr;
        auto& dst = state_.pickables[i];
        if (dst.node != instance.nodeId) dst.node = instance.nodeId;
        dst.asset = mesh;
        dst.model = instance.model;
        dst.pose = pose ? pose->pose.get() : nullptr;
        dst.morph = pose ? pose->morph : std::array<float, 2>{};
    }
    state_.asset = &asset_;
    state_.modelMatrix = currentModel_.data();
    state_.selectedPrimitiveIndex = selectedPrimitiveIndex_;
    state_.primitiveCount = asset_.primitives.size();
}

}  // namespace azurerender

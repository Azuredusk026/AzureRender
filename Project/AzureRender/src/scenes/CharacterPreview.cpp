#include "scenes/CharacterSceneRenderer.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/RenderMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
using namespace internal;

namespace {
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
        38, 50, 66, 255, 38, 50, 66, 255, 38, 50, 66, 255, 38, 50, 66, 255,
    };
    platformMaterial.normalTexturePresent = true;
    platformMaterial.normalWidth = 2;
    platformMaterial.normalHeight = 2;
    platformMaterial.normalPixels = {
        128, 128, 255, 255, 128, 128, 255, 255, 128, 128, 255, 255, 128, 128, 255, 255,
    };
    platformMaterial.metallicRoughnessWidth = 2;
    platformMaterial.metallicRoughnessHeight = 2;
    platformMaterial.metallicRoughnessPixels = {
        255, 210, 28, 255, 255, 210, 28, 255, 255, 210, 28, 255, 255, 210, 28, 255,
    };
    platformMaterial.specularEmissiveWidth = 2;
    platformMaterial.specularEmissiveHeight = 2;
    platformMaterial.specularEmissivePixels = {
        0, 0, 0, 96, 0, 0, 0, 96, 0, 0, 0, 96, 0, 0, 0, 96,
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

    const std::uint32_t materialIndex = static_cast<std::uint32_t>(asset.materials.size());
    asset.materials.push_back(std::move(platformMaterial));
    const std::uint32_t firstVertex = static_cast<std::uint32_t>(asset.vertices.size());
    const std::uint32_t firstIndex = static_cast<std::uint32_t>(asset.indices.size());

    asset.vertices.push_back({
        {boundsCenter[0], topY, boundsCenter[2]},
        {0.0F, 1.0F, 0.0F},
        {1.0F, 0.0F, 0.0F, 1.0F},
        {0.5F, 0.5F},
    });
    constexpr float kTwoPi = 6.28318530717958647692F;
    for (std::uint32_t segment = 0; segment < kSegments; ++segment) {
        const float angle = kTwoPi * static_cast<float>(segment) / static_cast<float>(kSegments);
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

    const std::uint32_t sideFirst = static_cast<std::uint32_t>(asset.vertices.size());
    for (std::uint32_t segment = 0; segment < kSegments; ++segment) {
        const float angle = kTwoPi * static_cast<float>(segment) / static_cast<float>(kSegments);
        const float cosine = std::cos(angle);
        const float sine = std::sin(angle);
        const float u = static_cast<float>(segment) / static_cast<float>(kSegments);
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
        asset.indices.insert(asset.indices.end(), {top, nextTop, bottom, bottom, nextTop, nextBottom});
    }

    if (!asset.texcoord1.empty()) asset.texcoord1.resize(asset.vertices.size(), {0, 0});
    if (!asset.vertexColors.empty()) asset.vertexColors.resize(asset.vertices.size(), {1, 1, 1, 1});
    asset.primitives.push_back({
        firstIndex,
        static_cast<std::uint32_t>(asset.indices.size()) - firstIndex,
        materialIndex,
        {boundsCenter[0], (topY + bottomY) * 0.5F, boundsCenter[2]},
    });
}
} // namespace

void CharacterSceneRenderer::preparePreview(LoadedAsset& primary, const std::string& resolvedAssetPath) {
    for (const AssetMaterial& material : primary.materials) {
        if (!faceSdfPrepared_ || !material.faceSdf.present) {
            continue;
        }
        if (faceSdfHeadNode_.has_value() && *faceSdfHeadNode_ != material.faceSdf.headNode) {
            throw std::runtime_error("Face SDF materials must share one headNode");
        }
        faceSdfHeadNode_ = material.faceSdf.headNode;
        azurerender::RuntimeDiagnostics::instance().print(
            "asset", "Face SDF: material=" + material.name +
                         ", texture=" + std::to_string(material.faceSdf.width) + 'x' +
                         std::to_string(material.faceSdf.height) + ", headNode=" + material.faceSdf.headNodeName +
                         ", schemaVersion=" + std::to_string(material.faceSdf.schemaVersion));
    }
    if (faceSdfHeadNode_.has_value() && *faceSdfHeadNode_ < primary.nodeWorldMatrices.size()) {
        const auto& head = primary.nodeWorldMatrices[*faceSdfHeadNode_];
        const Vector3 bindX = normalize({head[0], head[1], head[2]});
        const Vector3 bindY = normalize({head[4], head[5], head[6]});
        const Vector3 bindZ = normalize({head[8], head[9], head[10]});
        faceSdfBindBasis_ = {
            bindX[0], bindX[1], bindX[2], bindY[0], bindY[1], bindY[2], bindZ[0], bindZ[1], bindZ[2],
        };
        azurerender::RuntimeDiagnostics::instance().print("asset",
                                                          "Face SDF light frame: evaluated per instance");
    }
    footPivot_ = estimateFootPivot(primary);
    if (platformPrepared_) appendShowcasePlatform(primary, footPivot_);
    azurerender::RuntimeDiagnostics::instance().print(
        "asset", "Turntable foot pivot: [" + std::to_string(footPivot_[0]) + ", " +
                     std::to_string(footPivot_[1]) + ", " + std::to_string(footPivot_[2]) + "]");
    azurerender::RuntimeDiagnostics::instance().print("asset", "Asset path: " + resolvedAssetPath);
    azurerender::RuntimeDiagnostics::instance().print(
        "asset", "Loaded asset: " + std::to_string(primary.vertices.size()) + " vertices, " +
                     std::to_string(primary.indices.size()) + " indices, " +
                     std::to_string(primary.primitives.size()) + " primitives, " +
                     std::to_string(primary.materials.size()) + " materials");
    azurerender::RuntimeDiagnostics::instance().print("asset", "Material Class v1 inventory:");
    for (std::size_t index = 0; index < primary.materials.size(); ++index) {
        const AssetMaterial& material = primary.materials[index];
        std::stringstream inventory;
        inventory << "  [" << index << "] " << material.name << " -> "
                  << assetMaterialClassName(material.materialClass) << ", flags=0x" << std::hex
                  << material.materialFeatures << std::dec
                  << (material.materialProfileExplicit ? ", source=asset-extras" : ", source=fallback/inferred");
        azurerender::RuntimeDiagnostics::instance().print("asset", inventory.str());
    }
    std::stringstream skinning;
    skinning << "Skinning: " << (primary.hasSkin ? "enabled" : "static fallback") << ", "
             << primary.jointMatrices.size() << " joint matrices"
             << ", " << primary.morphTargetCount << " Morph targets";
    azurerender::RuntimeDiagnostics::instance().print("asset", skinning.str());
    azurerender::RuntimeDiagnostics::instance().print(
        "asset", "Morph weights: " + std::to_string(renderSettings_->morphWeights[0]) + ", " +
                     std::to_string(renderSettings_->morphWeights[1]));
    std::string animationLine = "Animations: " + std::to_string(primary.animations.size());
    if (!primary.animations.empty()) {
        const auto& animation = primary.animations.front();
        animationLine += " (playing \"" + animation.name + "\", " +
                         std::to_string(animation.endTime - animation.startTime) + " s loop)";
    }
    azurerender::RuntimeDiagnostics::instance().print("asset", animationLine);
    playback_.resetForLoad();
}

} // namespace azurerender

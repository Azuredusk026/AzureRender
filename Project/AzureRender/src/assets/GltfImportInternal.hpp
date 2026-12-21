#pragma once

#include "assets/GltfLoader.hpp"
#include "assets/GltfImageBatch.hpp"

#include <map>

namespace tinygltf {
struct Accessor;
class Model;
class Node;
struct Primitive;
class TinyGLTF;
}

namespace azurerender { class GltfSceneImageCache; }
namespace azurerender::gltf {

using Matrix4 = std::array<double, 16>;

Matrix4 identityMatrix();
Matrix4 multiply(const Matrix4& left, const Matrix4& right);
Matrix4 nodeTransform(const tinygltf::Node& node);

// The container owns normalized buffers for the duration of the import.
const unsigned char* accessorData(const tinygltf::Model& model, const tinygltf::Accessor& accessor);
std::size_t accessorStride(const tinygltf::Model& model, const tinygltf::Accessor& accessor);

void loadNodesAndSkeleton(const tinygltf::Model& model, LoadedAsset& asset);
std::vector<int> loadAnimationData(const tinygltf::Model& model, LoadedAsset& asset);
void readVertexDeformation(const tinygltf::Model& model, const tinygltf::Primitive& primitive,
                           std::vector<AssetVertex>& vertices, LoadedAsset& asset);
void appendMorphRange(const tinygltf::Model& model, const tinygltf::Primitive& primitive,
                      std::uint32_t nodeIndex, std::uint32_t baseVertex, const Matrix4& transform,
                      bool skinned, const std::vector<std::array<float, 2>>& directionLengths,
                      LoadedAsset& asset);

void appendGeometry(const tinygltf::Model& model, std::uint32_t fallbackMaterial,
                    const std::vector<int>& rigidJoints, LoadedAsset& asset);

struct AuthoredImageData {
    std::vector<ImageMipLevel> levels;
    std::string compression;
};
using AuthoredImageMips = std::map<int, AuthoredImageData>;
struct ImageImportState {
    AuthoredImageMips authored;
    GltfSceneImageCache* cache = nullptr;
    GltfImageBatch batch;
};

// Owned by one import. The image callback borrows this state only during parsing.
class MaterialImport final {
public:
    void attach(tinygltf::TinyGLTF& loader, GltfSceneImageCache* cache = nullptr);
    void enableImageBatch(const char* value) { images_.batch.enable(value); }
    void completeImages(tinygltf::Model& model, std::string& warnings);
    void observe(const unsigned char* data, std::size_t size, bool binary);
    void validateSource(const tinygltf::Model& model) const;
    std::uint32_t append(const tinygltf::Model& model, LoadedAsset& asset,
                         const std::vector<nlohmann::json>* imageSettings) const;
    std::vector<AssetMaterial> read(const tinygltf::Model& model,
                                    const std::vector<nlohmann::json>& imageSettings) const;

private:
    ImageImportState images_;
    std::vector<bool> authoredAlpha_;
};

unsigned surfaceUvSet(const tinygltf::Model& model, int materialIndex);
void validateTextures(const LoadedAsset& asset);
} // namespace azurerender::gltf

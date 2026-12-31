#include "assets/GltfLoader.hpp"
#include "assets/GltfImportInternal.hpp"
#include "assets/GltfSceneImageCache.hpp"
#include "assets/MaterialFrame.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#define TINYGLTF_IMPLEMENTATION
#include <tiny_gltf.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "assets/GltfAccessorValidation.hpp"

namespace azurerender::gltf {

Matrix4 identityMatrix() {
    return {
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0,
    };
}

Matrix4 multiply(const Matrix4& left, const Matrix4& right) {
    Matrix4 result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t inner = 0; inner < 4; ++inner) {
                result[column * 4 + row] +=
                    left[inner * 4 + row] * right[column * 4 + inner];
            }
        }
    }
    return result;
}

Matrix4 nodeTransform(const tinygltf::Node& node) {
    if (node.matrix.size() == 16) {
        Matrix4 result{};
        std::copy(node.matrix.begin(), node.matrix.end(), result.begin());
        return result;
    }

    const double translationX = node.translation.size() == 3 ? node.translation[0] : 0.0;
    const double translationY = node.translation.size() == 3 ? node.translation[1] : 0.0;
    const double translationZ = node.translation.size() == 3 ? node.translation[2] : 0.0;
    const double scaleX = node.scale.size() == 3 ? node.scale[0] : 1.0;
    const double scaleY = node.scale.size() == 3 ? node.scale[1] : 1.0;
    const double scaleZ = node.scale.size() == 3 ? node.scale[2] : 1.0;
    const double x = node.rotation.size() == 4 ? node.rotation[0] : 0.0;
    const double y = node.rotation.size() == 4 ? node.rotation[1] : 0.0;
    const double z = node.rotation.size() == 4 ? node.rotation[2] : 0.0;
    const double w = node.rotation.size() == 4 ? node.rotation[3] : 1.0;

    Matrix4 result = {
        (1.0 - 2.0 * y * y - 2.0 * z * z) * scaleX,
        (2.0 * x * y + 2.0 * w * z) * scaleX,
        (2.0 * x * z - 2.0 * w * y) * scaleX,
        0.0,
        (2.0 * x * y - 2.0 * w * z) * scaleY,
        (1.0 - 2.0 * x * x - 2.0 * z * z) * scaleY,
        (2.0 * y * z + 2.0 * w * x) * scaleY,
        0.0,
        (2.0 * x * z + 2.0 * w * y) * scaleZ,
        (2.0 * y * z - 2.0 * w * x) * scaleZ,
        (1.0 - 2.0 * x * x - 2.0 * y * y) * scaleZ,
        0.0,
        translationX, translationY, translationZ, 1.0,
    };
    return result;
}

const unsigned char* accessorData(
    const tinygltf::Model& model,
    const tinygltf::Accessor& accessor) {
    const auto& view = model.bufferViews.at(static_cast<std::size_t>(accessor.bufferView));
    const auto& buffer = model.buffers.at(static_cast<std::size_t>(view.buffer));
    return buffer.data.data() + view.byteOffset + accessor.byteOffset;
}

std::size_t accessorStride(
    const tinygltf::Model& model,
    const tinygltf::Accessor& accessor) {
    const auto& view = model.bufferViews.at(static_cast<std::size_t>(accessor.bufferView));
    const int stride = accessor.ByteStride(view);
    if (stride <= 0) {
        throw std::runtime_error("glTF accessor has an invalid byte stride");
    }
    return static_cast<std::size_t>(stride);
}

} // namespace azurerender::gltf

namespace {
using ImageSettings = std::vector<nlohmann::json>;

// One import owns both the decoded buffers and the image callback state.
// The parser is local to each read. Its callbacks cannot outlive this document.
struct ImportDocument {
    tinygltf::Model model;
    azurerender::gltf::MaterialImport materials;

    void readFile(const std::string& path, bool binary, bool& selfContained,
                  azurerender::GltfSceneImageCache* cache);
    void readEmbedded(const std::string& bytes, bool binary);
    LoadedAsset assemble(const ImageSettings* settings = nullptr);
};

void ImportDocument::readFile(const std::string& path, bool binary, bool& selfContained,
                              azurerender::GltfSceneImageCache* cache) {
    bool readRoot = false;
    tinygltf::TinyGLTF loader;
    loader.SetStoreOriginalJSONForExtrasAndExtensions(true);
    materials.attach(loader, cache);
    // At most one document may schedule the bounded image batch at a time.
    const auto* imageJobs = std::getenv("AZURERENDER_GLTF_IMAGE_JOBS");
    materials.enableImageBatch(imageJobs ? imageJobs : "1");
    std::string error, warning;
    tinygltf::FsCallbacks fs{
        [&](const std::string& file, void* user) {
            if (readRoot) selfContained = false;
            return tinygltf::FileExists(file, user);
        },
        &tinygltf::ExpandFilePath,
        [&](std::vector<unsigned char>* output, std::string* diagnostic, const std::string& file, void* user) {
            const bool success = tinygltf::ReadWholeFile(output, diagnostic, file, user);
            if (readRoot) selfContained = false;
            if (success && !readRoot) {
                materials.observe(output->data(), output->size(), binary);
                readRoot = true;
            }
            return success;
        },
        &tinygltf::WriteWholeFile, &tinygltf::GetFileSizeInBytes, nullptr};
    if (!loader.SetFsCallbacks(fs, &error))
        throw std::runtime_error("Cannot observe authored material fields: " + error);
    const bool loaded = binary
        ? loader.LoadBinaryFromFile(&model, &error, &warning, path)
        : loader.LoadASCIIFromFile(&model, &error, &warning, path);
    if (loaded) materials.completeImages(model, warning);
    if (!warning.empty())
        azurerender::RuntimeDiagnostics::instance().warning("asset", "[glTF] " + warning);
    if (!loaded) throw std::runtime_error("Unable to load glTF asset: " + error);
    materials.validateSource(model);
}

void ImportDocument::readEmbedded(const std::string& bytes, bool binary) {
    constexpr std::size_t sourceBudget = 128U * 1024U * 1024U;
    if (bytes.empty() || bytes.size() > sourceBudget)
        throw std::invalid_argument("Embedded glTF source exceeds byte budget");

    bool external = false;
    const auto reject = [&external] {
        external = true;
        return false;
    };
    tinygltf::TinyGLTF loader;
    materials.attach(loader);
    loader.SetStoreOriginalJSONForExtrasAndExtensions(true);
    tinygltf::FsCallbacks fs;
    fs.FileExists = [&](const std::string&, void*) { return reject(); };
    fs.ExpandFilePath = [](const std::string& path, void*) { return path; };
    fs.ReadWholeFile = [&](std::vector<unsigned char>*, std::string*, const std::string&, void*) {
        return reject();
    };
    fs.WriteWholeFile = [&](std::string*, const std::string&, const std::vector<unsigned char>&, void*) {
        return reject();
    };
    fs.GetFileSizeInBytes = [&](std::size_t*, std::string*, const std::string&, void*) { return reject(); };
    fs.user_data = nullptr;
    std::string error, warning;
    if (!loader.SetFsCallbacks(fs, &error))
        throw std::runtime_error("Cannot establish embedded asset filesystem boundary: " + error);
    const auto size = static_cast<unsigned>(bytes.size());
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    const bool loaded = binary
        ? loader.LoadBinaryFromMemory(&model, &error, &warning, data, size)
        : loader.LoadASCIIFromString(&model, &error, &warning, bytes.data(), size, "");
    if (external) throw std::invalid_argument("Embedded model candidates require embedded buffers and images");
    if (!loaded) throw std::invalid_argument("Invalid embedded model candidate: " + error);
    materials.observe(data, bytes.size(), binary);
    materials.validateSource(model);
}

ImageSettings fileImageSettings(const tinygltf::Model& model, const std::filesystem::path& directory,
                                bool& selfContained) {
    ImageSettings settings(model.images.size());
    for (std::size_t index = 0; index < model.images.size(); ++index) {
        const auto& uri = model.images[index].uri;
        if (uri.empty() || uri.rfind("data:", 0) == 0) continue;
        selfContained = false;
        const auto sidecar = directory / std::filesystem::u8path(uri + ".azmeta");
        if (!std::filesystem::exists(sidecar)) continue;
        std::ifstream input(sidecar);
        nlohmann::json metadata;
        input >> metadata;
        const auto source = metadata.value("settings", nlohmann::json::object());
        if (source.contains("texture")) settings[index] = source.at("texture");
    }
    return settings;
}

LoadedAsset ImportDocument::assemble(const ImageSettings* settings) {
    normalizeGltfAccessors(model);
    LoadedAsset asset;
    const auto fallback = materials.append(model, asset, settings);
    azurerender::gltf::loadNodesAndSkeleton(model, asset);
    // Material frames require the node table. Mesh emission requires the joint palette.
    static_cast<void>(azurerender::resolveMaterialFrame(asset));
    const auto rigidJoints = azurerender::gltf::loadAnimationData(model, asset);
    azurerender::gltf::appendGeometry(model, fallback, rigidJoints, asset);
    return asset;
}
} // namespace

LoadedAsset loadGltfAsset(const std::string& path) {
    bool selfContained{};
    return loadGltfAsset(path, selfContained);
}

LoadedAsset loadGltfAsset(const std::string& path, bool& selfContained) {
    return azurerender::loadSceneGltfAsset(path, selfContained, nullptr);
}

LoadedAsset azurerender::loadSceneGltfAsset(const std::string& path, bool& selfContained,
                                           GltfSceneImageCache* images) {
    selfContained = true;
    const auto file = std::filesystem::u8path(path);
    auto extension = file.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    ImportDocument document;
    document.readFile(path, extension == ".glb", selfContained, images);
    const auto settings = fileImageSettings(document.model, file.parent_path(), selfContained);
    auto asset = document.assemble(&settings);
    azurerender::gltf::validateTextures(asset);
    validateOutlineMaterialInputs(asset);
    validateLightmapInputs(asset);
    return asset;
}

LoadedAsset loadEmbeddedGltfAsset(const std::string& bytes, bool binary) {
    ImportDocument document;
    document.readEmbedded(bytes, binary);
    auto asset = document.assemble();
    validateOutlineMaterialInputs(asset);
    validateLightmapInputs(asset);
    return asset;
}

std::vector<AssetMaterial> loadEmbeddedGltfMaterials(
    const std::string& bytes, bool binary, const std::vector<nlohmann::json>& imageSettings) {
    ImportDocument document;
    document.readEmbedded(bytes, binary);
    return document.materials.read(document.model, imageSettings);
}

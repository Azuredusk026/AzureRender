#include "render/scene_passes/StaticDepthIndices.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "assets/GltfLoader.hpp"
#include <algorithm>
#include <cmath>
#include <array>
#include <utility>
#include <cstring>
#include <stdexcept>

namespace azurerender {
namespace {
void stageLightmapCoordinates(const LoadedAsset& mesh, void* mapped) {
    if (std::none_of(mesh.materials.begin(), mesh.materials.end(), [](const auto& m) { return m.lightmap.has_value(); }))
        return;
    validateLightmapInputs(mesh);
    auto* bytes = static_cast<unsigned char*>(mapped);
    for (const auto& primitive : mesh.primitives) {
        const auto& map = mesh.materials.at(primitive.materialIndex).lightmap;
        if (!map) continue;
        const auto& st = map->scaleOffset;
        for (std::size_t i = 0; i < primitive.indexCount; ++i) {
            const auto vertex = mesh.indices.at(static_cast<std::size_t>(primitive.firstIndex) + i);
            const auto& uv = mesh.texcoord1.at(vertex);
            const auto quantize = [&](int axis) {
                return static_cast<std::uint32_t>(std::lround((uv[axis] * st[axis] + st[axis + 2]) * 32767.F));
            };
            // Location 8 is a tagged union in GPU staging only. Negative normal
            // floats reserve 30 payload bits without NaNs or denormals. mesh.vert
            // unpacks both coordinates before raster interpolation.
            const std::uint32_t packed = 0x80800000U + (quantize(0) | (quantize(1) << 15U));
            auto* slot = bytes + vertex * sizeof(AssetVertex) + offsetof(AssetVertex, browMask);
            std::uint32_t previous;
            std::memcpy(&previous, slot, sizeof(previous));
            if (previous && previous != packed)
                throw std::invalid_argument("Shared vertex has incompatible lightmap coordinates");
            std::memcpy(slot, &packed, sizeof(packed));
        }
    }
}
}

SceneMeshStore::SceneMeshStore(rhi::IGpuAllocator& allocator, CopyBuffer copy, std::size_t count)
    : allocator_(allocator), copy_(std::move(copy)), expectedMeshes_(count) {
    if (!copy_) throw std::invalid_argument("Mesh upload requires a transfer service");
    meshes_.reserve(count);
}

rhi::GpuBuffer SceneMeshStore::transfer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
                                         const LoadedAsset* vertexSource) {
    rhi::GpuBuffer staging{}, target{};
    try {
        staging = allocator_.createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        if (!staging.mapped) throw std::runtime_error("Mesh upload requires mapped staging memory");
        std::memcpy(staging.mapped, data, static_cast<std::size_t>(size));
        if (vertexSource) stageLightmapCoordinates(*vertexSource, staging.mapped);
        target = allocator_.createBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT | usage, false);
        copy_(staging, target, size);
        allocator_.destroyBuffer(staging);
        return target;
    } catch (...) {
        allocator_.destroyBuffer(staging);
        allocator_.destroyBuffer(target);
        throw;
    }
}

void SceneMeshStore::upload(std::size_t key, const LoadedAsset& mesh) {
    if (uploading_) throw std::logic_error("Mesh upload is already in progress");
    if (key >= expectedMeshes_) throw std::out_of_range("Mesh key exceeds the scene layout");
    if (key != meshes_.size()) throw std::logic_error("Upload meshes in scene layout order");
    if (!mesh.vertexColors.empty() && mesh.vertexColors.size() != mesh.vertices.size())
        throw std::invalid_argument("Vertex color stream must match the mesh vertex count");
    uploading_ = true;
    Streams pending{};
    rhi::GpuBuffer white{};
    try {
        if (!white_.buffer) {
            const std::array<float,4> rgba{1,1,1,1};
            white = transfer(rgba.data(), sizeof(rgba), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        }
        pending.vertices = transfer(mesh.vertices.data(), mesh.vertices.size() * sizeof(AssetVertex),
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &mesh);
        const auto combined = depth_index::withinBudget(mesh.indices.size(), expectedMeshes_)
            ? depth_index::build(mesh) : std::vector<std::uint32_t>{};
        const auto& indices = combined.empty() ? mesh.indices : combined;
        const auto requested = indices.size() * sizeof(std::uint32_t);
        pending.indices = transfer(indices.data(), requested, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        if (pending.indices.size != requested)
            throw std::runtime_error("Unexpected index stream size");
        if (!mesh.vertexColors.empty())
            pending.colors = transfer(mesh.vertexColors.data(), mesh.vertexColors.size() * sizeof(std::array<float,4>),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        else if (std::any_of(mesh.materials.begin(), mesh.materials.end(), [](const auto& m) {
            return m.materialClass == AssetMaterialClass::Environment;
        })) {
            // The environment class reads a per-vertex stream. Missing COLOR_0 is white.
            const std::vector<std::array<float, 4>> neutral(mesh.vertices.size(), {1, 1, 1, 1});
            pending.colors = transfer(neutral.data(), neutral.size() * sizeof(neutral.front()),
                                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        }
        meshes_.push_back(pending);
        if (white.buffer) white_ = white;
        uploading_ = false;
    } catch (...) {
        retire(pending);
        allocator_.destroyBuffer(white);
        uploading_ = false;
        throw;
    }
}

void SceneMeshStore::retire(Streams& streams) noexcept {
    allocator_.destroyBuffer(streams.indices);
    allocator_.destroyBuffer(streams.vertices);
    allocator_.destroyBuffer(streams.colors);
}

void SceneMeshStore::clear() {
    if (uploading_) throw std::logic_error("Cannot retire meshes during an upload");
    retireAll();
}

void SceneMeshStore::retireAll() noexcept {
    for (auto& mesh : meshes_) retire(mesh);
    meshes_.clear();
    allocator_.destroyBuffer(white_);
}
} // namespace azurerender

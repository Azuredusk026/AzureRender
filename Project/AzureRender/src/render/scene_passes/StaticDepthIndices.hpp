#pragma once
#include "render/MaterialPipelinePolicy.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace azurerender::depth_index {
// One store reserves equal shares of at most 32 MiB of optional index data.
// A single mesh may add at most 8 MiB. Account in indices to avoid overflow.
inline constexpr bool withinBudget(std::size_t count, std::size_t meshCount) noexcept {
    constexpr std::size_t perMesh = (8u << 20) / sizeof(std::uint32_t);
    constexpr std::size_t perStore = (32u << 20) / sizeof(std::uint32_t);
    return meshCount && count <= perMesh && count <= perStore / meshCount;
}

inline bool eligible(const LoadedAsset& mesh) noexcept {
    if (mesh.hasSkin || mesh.morphTargetCount || !mesh.morphRanges.empty() || !mesh.animations.empty())
        return false;
    for (const auto& primitive : mesh.primitives) {
        if (primitive.materialIndex >= mesh.materials.size())
            return false;
        const auto& material = mesh.materials[primitive.materialIndex];
        if (material.showcasePlatform > .5f)
            continue;
        if (!ordinaryOpaqueMaterial(material) || material.materialStencil.enabled
            || material.outlineSurface.present || material.coverageTexture.present)
            return false;
    }
    return !mesh.primitives.empty();
}

template <class T, std::size_t N>
bool identical(const std::array<T, N>& a, const std::array<T, N>& b) noexcept {
    return std::memcmp(a.data(), b.data(), sizeof(T) * N) == 0;
}

// Retain the canonical stream at offset zero. Only pipelines without fragment
// coverage may use the second stream. Order and winding stay identical.
inline std::vector<std::uint32_t> build(const LoadedAsset& mesh) {
    constexpr std::size_t tableSize = 8192;
    constexpr std::uint32_t empty = std::numeric_limits<std::uint32_t>::max();
    const auto count = mesh.indices.size();
    if (count < tableSize * 3 || count > empty / 2 || mesh.vertices.size() < tableSize || !eligible(mesh))
        return {};
    std::array<std::uint32_t, tableSize> recent;
    recent.fill(empty);
    std::vector<std::uint32_t> result;
    result.reserve(count * 2);
    result.insert(result.end(), mesh.indices.begin(), mesh.indices.end());
    std::size_t aliases = 0;
    for (auto index : mesh.indices) {
        if (index >= mesh.vertices.size())
            return {};
        const auto& current = mesh.vertices[index];
        std::uint32_t hash = 2166136261u;
        for (const float coordinate : current.position) {
            if (!std::isfinite(coordinate))
                return {};
            std::uint32_t bits;
            std::memcpy(&bits, &coordinate, sizeof(bits));
            hash = (hash ^ bits) * 16777619u;
        }
        auto& slot = recent[(hash ^ (hash >> 16)) & (tableSize - 1)];
        if (slot != empty && slot != index) {
            const auto& other = mesh.vertices[slot];
            if (identical(current.position, other.position) && identical(current.joints, other.joints)
                && identical(current.weights, other.weights) && identical(current.morph0, other.morph0)
                && identical(current.morph1, other.morph1)) {
                index = slot;
                ++aliases;
            }
        }
        slot = index;
        result.push_back(index);
    }
    if (aliases < count / 8)
        return {};
    return result;
}

inline std::uint32_t first(const LoadedAsset& mesh, const AssetPrimitive& primitive,
                           std::uint64_t indexBytes, bool covered) noexcept {
    const auto count = mesh.indices.size();
    if (!covered || count > std::numeric_limits<std::uint32_t>::max() / 2
        || indexBytes != 2 * count * sizeof(std::uint32_t)
        || primitive.firstIndex > count || primitive.indexCount > count - primitive.firstIndex)
        return primitive.firstIndex;
    return static_cast<std::uint32_t>(count) + primitive.firstIndex;
}
} // namespace azurerender::depth_index

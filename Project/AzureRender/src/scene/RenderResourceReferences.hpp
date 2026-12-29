#pragma once

#include "scene/GranularSurface.hpp"
#include "scene/RenderComponentSet.hpp"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace azurerender::scene {

// A component may read geometry without placing another visible mesh.
// Retain its source across enable/disable so toggling is a per-frame edit.
inline std::string_view componentMeshReference(const RenderComponentSet* components) {
    if (!components) return {};
    const auto* surface = components->get<GranularSurface>();
    return surface ? std::string_view(surface->heightResource) : std::string_view{};
}

// Views borrow stable strings from the document/snapshot for the duration of a query.
template<class Node>
[[nodiscard]] std::unordered_set<std::string_view> referencedRenderResources(const std::vector<Node>& nodes) {
    std::unordered_set<std::string_view> result;
    result.reserve(nodes.size());
    for (const auto& node : nodes) {
        if (!node.resourceId.empty()) result.emplace(node.resourceId);
        const auto mesh = componentMeshReference(node.renderComponents.get());
        if (!mesh.empty()) result.emplace(mesh);
    }
    return result;
}

// Reject dangling bindings before replacing the live document or renderer.
template<class Scene>
void validateRenderReferences(const Scene& scene) {
    for (const auto& node : scene.nodes) {
        if (!node.renderComponents) continue;
        const auto mesh = componentMeshReference(node.renderComponents.get());
        if (!mesh.empty() && std::none_of(scene.resources.begin(), scene.resources.end(),
                                          [&](const auto& item) { return item.id == mesh; }))
            throw std::invalid_argument("Unknown component mesh on " + node.id + ": " + std::string(mesh));
        const auto* surface = node.renderComponents->template get<GranularSurface>();
        if (!surface || surface->actor.empty()) continue;
        const auto actor = std::find_if(scene.nodes.begin(), scene.nodes.end(),
            [&](const auto& item) { return item.id == surface->actor; });
        if (actor == scene.nodes.end() || !actor->parentId.empty())
            throw std::invalid_argument("Expected a root surface actor on " + node.id + ": " + surface->actor);
    }
}

} // namespace azurerender::scene

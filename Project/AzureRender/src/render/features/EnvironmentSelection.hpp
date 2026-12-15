#pragma once

#include "scene/RenderComponentSet.hpp"
#include "scene/SceneDescription.hpp"

namespace azurerender {

// Copy the first enabled component in snapshot order. An absent component
// keeps its type defaults. Explicitly disabled entries suppress those defaults.
// The returned set is borrowed from the snapshot for same-node companions.
template<class Component>
const scene::RenderComponentSet* selectEnvironmentComponent(
    const scene::SceneDescription* snapshot, Component& settings) {
    settings = {};
    if (!snapshot) return nullptr;

    for (const auto& node : snapshot->nodes) {
        if (!node.renderComponents) continue;
        const auto* component = node.renderComponents->get<Component>();
        if (!component) continue;
        if (!component->enabled) {
            settings.enabled = false;
            continue;
        }
        settings = *component;
        return node.renderComponents.get();
    }
    return nullptr;
}

} // namespace azurerender

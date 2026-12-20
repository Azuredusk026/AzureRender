#pragma once

namespace azurerender {
class ComponentRegistry;

// Register view data after generated bindings and before sealing the registry.
void registerRenderComponents(ComponentRegistry& registry);
} // namespace azurerender

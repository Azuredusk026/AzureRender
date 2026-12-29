#pragma once
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshLighting.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "scenes/mesh/ReflectionResources.hpp"
#include "scenes/mesh/OutlineResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "scenes/SceneShadowBinding.hpp"

namespace azurerender::mesh {
// A view owns its GPU allocations. Individual features borrow the typed
// stores they consume. No feature owns or reaches through a scene renderer.
struct MeshResources {
    RenderDeviceContext device;
    MeshViewData view;
    MeshInventory inventory;
    MeshMaterialResources bindings;
    MeshLighting lighting;
    GeometryResources geometry;
    ShadowResources shadows;
    ReflectionResources reflection;
    OutlineResources outline;
    SurfaceResources surface;

    SceneShadowBinding shadowBinding() const noexcept {
        return {shadows.imageView, shadows.sampler, shadows.cascadeResolution, shadows.activeShadowCascades};
    }
};
} // namespace azurerender::mesh

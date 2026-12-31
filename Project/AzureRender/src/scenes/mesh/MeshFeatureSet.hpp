#pragma once
#include "scenes/mesh/MeshResources.hpp"
#include "scenes/mesh/MeshFramePlan.hpp"
#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/ShadowFeature.hpp"
#include "scenes/mesh/OutlineAndPostFeature.hpp"
#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/ReflectionFeature.hpp"
#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/DepthOnlyFeature.hpp"

namespace azurerender::mesh {
struct MeshFeatureSet final {
    explicit MeshFeatureSet(MeshResources& data)
        : geometry{data.device,   data.view,    data.inventory, data.bindings,
                   data.geometry, data.surface, data.shadows,   data.outline},
          shadows{data.device,   data.view,     data.inventory, data.bindings,
                  data.lighting, data.geometry, data.surface,   data.shadows},
          outline{data.device, data.view, data.inventory, data.bindings, data.geometry, data.surface, data.outline},
          draws{data.inventory, data.bindings, data.surface, data.lighting.fog, data.geometry.occlusion, outline},
          reflections{data.device,  data.view,       data.inventory, data.bindings, data.geometry,
                      data.surface, data.reflection, geometry,       draws},
          surfaces{data.device,   data.view,    data.inventory, data.bindings,   data.lighting,
                   data.geometry, data.surface, data.shadows,   data.reflection, data.outline,
                   geometry,      outline,      draws},
          depth{data.device, data.view, data.inventory, data.bindings, data.surface, data.geometry, draws} {}
    MeshFeatureSet(const MeshFeatureSet&) = delete;
    MeshFeatureSet& operator=(const MeshFeatureSet&) = delete;
    void select(const MeshFeatureSelection&);
    void attachTargets(const RenderContext&, MeshResources&);
    void detachTargets(const RenderContext&, MeshResources&);
    SkinningAndCullingFeature geometry;
    ShadowFeature shadows;
    OutlineAndPostFeature outline;
    MeshDrawEncoder draws;
    ReflectionFeature reflections;
    OpaqueAndTransparentFeature surfaces;
    DepthOnlyFeature depth;

    MeshFramePlan frames;
};
} // namespace azurerender::mesh

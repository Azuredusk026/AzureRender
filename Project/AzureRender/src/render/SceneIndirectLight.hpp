#pragma once

#include "render/DynamicIrradiance.hpp"
#include "scene/IndirectLightComponents.hpp"
#include "scene/RenderComponentSet.hpp"
#include <memory>
#include <optional>

namespace azurerender {

// The transport topology is immutable for a loaded scene. Light properties and
// the world matrices of blocker nodes are read from the current render snapshot.
class SceneIndirectLight final {
public:
    using Worlds=std::vector<internal::Matrix4>;
    using Row=DynamicIrradiance::Row;

    static std::unique_ptr<SceneIndirectLight> create(const scene::SceneDescription& scene) {
        using namespace internal;
        const auto selected=gridIndex(scene);
        if (!selected) return {};
        const auto& grid=*scene.nodes[*selected].renderComponents->get<scene::IndirectLightGrid>();
        std::size_t cycles=0;
        const auto world=scene::resolveNodeWorldTransforms(scene,&cycles);
        if (cycles) throw std::invalid_argument("Indirect light requires acyclic world transforms");
        DynamicIrradianceSettings settings;
        settings.origin=transformPosition(world[*selected],{});
        settings.spacing=grid.spacing;
        settings.dimensions={grid.sizeX,grid.sizeY,grid.sizeZ};
        settings.intensity=grid.intensity;
        settings.bounces=grid.bounces;
        settings.responseSeconds=grid.responseSeconds;
        std::vector<std::size_t> indices;
        for (std::size_t i=0;i<scene.nodes.size();++i) {
            const auto& node=scene.nodes[i];
            if (!node.renderComponents) continue;
            const auto& components=*node.renderComponents;
            if (const auto* p=components.get<scene::DiffuseReflector>();p && p->enabled) {
                const auto& m=world[i];
                const auto center=transformPosition(m,{});
                const auto u=scaleVector({m[0],m[1],m[2]},.5F*p->width);
                const auto v=scaleVector({m[4],m[5],m[6]},.5F*p->height);
                settings.patches.push_back({center,u,v,p->albedo,p->emission});
            }
            if (const auto* o=components.get<scene::IndirectLightBlocker>();o && o->enabled) {
                settings.occluders.push_back({node.id,o->offset,o->radius,o->opacity});
                indices.push_back(i);
            }
        }
        return std::make_unique<SceneIndirectLight>(settings,std::move(indices));
    }

    static std::optional<std::size_t> gridIndex(const scene::SceneDescription& scene) {
        std::optional<std::size_t> selected;
        for (std::size_t i=0;i<scene.nodes.size();++i) {
            const auto& components=scene.nodes[i].renderComponents;
            if (!components) continue;
            const auto* grid=components->get<scene::IndirectLightGrid>();
            if (!grid || !grid->enabled) continue;
            if (selected) throw std::invalid_argument("Expected one active indirect light grid");
            selected=i;
        }
        return selected;
    }

    SceneIndirectLight(const DynamicIrradianceSettings& settings,std::vector<std::size_t> indices)
        : transport_(settings),blockers_(settings.occluders),indices_(std::move(indices)) {
        if (blockers_.size()!=indices_.size()) throw std::invalid_argument("Incorrect indirect blocker bindings");
        spheres_.reserve(blockers_.size());
    }

    void update(const scene::SceneDescription& scene, const Worlds& world, double delta, bool lighting) {
        using namespace internal;
        spheres_.clear();
        for (std::size_t i=0;i<indices_.size();++i) {
            const auto index=indices_[i];
            const auto& bound=blockers_[i];
            const auto& node=scene.nodes.at(index);
            if (node.id!=bound.node) throw std::invalid_argument("Indirect light blocker requires scene reload");
            // Nodes with no mesh carry components only. They have no draw
            // visibility, but their enabled blocker is still part of the scene.
            if (!node.resourceId.empty() && !node.visible) continue;
            const auto& m=world.at(index);
            const float scale=std::max({vectorLength({m[0],m[1],m[2]}),vectorLength({m[4],m[5],m[6]}),
                                        vectorLength({m[8],m[9],m[10]})});
            if (scale>0) spheres_.push_back({transformPosition(m,bound.offset),bound.radius*scale,bound.opacity});
        }
        static const std::vector<scene::SceneLightDesc> noLights;
        transport_.update(lighting ? scene.lights : noLights,spheres_,delta);
    }

    const std::vector<Row>& rows() const noexcept { return transport_.rows(); }
    std::size_t linkCount() const noexcept { return transport_.transportLinks(); }

private:
    DynamicIrradiance transport_;
    std::vector<IrradianceOccluder> blockers_;
    std::vector<std::size_t> indices_;
    std::vector<DynamicIrradiance::Sphere> spheres_;
};

} // namespace azurerender

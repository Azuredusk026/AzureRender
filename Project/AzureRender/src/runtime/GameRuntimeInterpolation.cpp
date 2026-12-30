#include "runtime/GameRuntime.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "scene/MaterialEmission.hpp"
#include "scene/MeshStrands.hpp"
#include "scene/RenderComponentSet.hpp"

#include <cmath>
#include <utility>

namespace azurerender {
namespace {
// Level projections are immutable. Only republish a changed control, retaining
// unrelated render components and all snapshots still owned by recording jobs.
template<class Control, class Equal>
void synchronizeControl(RuntimeLifecycle& runtime, SceneDocument& frame, Equal equal) {
    const auto& world = runtime.world();
    const auto* controls = world.findComponentArray<Control>();
    if (!controls) return;
    std::map<std::string, ecs::Entity> owners;
    for (const auto entity : controls->entities()) {
        auto id = runtime.nodeId(entity);
        if (!id.empty()) owners.emplace(std::move(id), entity);
    }
    for (auto& node : frame.nodes) {
        auto& fields = node.renderComponents;
        const auto* stored = fields ? fields->get<Control>() : nullptr;
        const auto owner = owners.find(node.id);
        const auto* live = owner == owners.end() ? nullptr : controls->tryGet(owner->second);
        if ((!live && !stored) || (live && stored && equal(*live,*stored))) continue;
        auto next = fields ? std::make_shared<scene::RenderComponentSet>(*fields)
                           : std::make_shared<scene::RenderComponentSet>();
        if (live) {
            next->values[Control::kTypeId] = *live;
            next->envelopes[Control::kTypeId] =
                runtimeComponentRegistry().encode(Control::kTypeId, world, owner->second);
        } else {
            next->values.erase(Control::kTypeId);
            next->envelopes.erase(Control::kTypeId);
        }
        fields = std::move(next);
    }
}
} // namespace

SceneDocument GameRuntime::renderScene() {
    SceneDocument scene;
    renderScene(scene);
    return scene;
}

void GameRuntime::renderScene(SceneDocument& scene) {
    runtime_.snapshotScene(scene);
    interpolateScene(scene);
}

void GameRuntime::renderScene(SceneDocument& scene, RuntimeSceneSnapshotCache& snapshots) {
    runtime_.snapshotScene(scene, snapshots);
    interpolateScene(scene);
}

void GameRuntime::interpolateScene(SceneDocument& scene) const {
    synchronizeControl<scene::MaterialEmission>(runtime_, scene, [](const auto& a, const auto& b) {
        return a.gain == b.gain && a.slot == b.slot && a.targetNode == b.targetNode &&
               a.playColorTrack == b.playColorTrack && a.trackStartSeconds == b.trackStartSeconds;
    });
    synchronizeControl<scene::MeshStrands>(runtime_, scene, std::equal_to<scene::MeshStrands>{});
    const float alpha = renderAlpha();
    if (alpha >= 1.0F) return;
    for (auto& node : scene.nodes) {
        const auto* previous = previousTransforms_.find(node.id);
        if (!previous) continue;
        if (previous->translation != node.translation) {
            for (unsigned axis = 0; axis < 3; ++axis)
                node.translation[axis] = previous->translation[axis] +
                    (node.translation[axis] - previous->translation[axis]) * alpha;
        }
        if (previous->rotation != node.rotation) {
            for (unsigned axis = 0; axis < 3; ++axis)
                node.rotation[axis] = previous->rotation[axis] +
                    std::remainder(node.rotation[axis] - previous->rotation[axis], 360.0F) * alpha;
        }
    }
}
} // namespace azurerender

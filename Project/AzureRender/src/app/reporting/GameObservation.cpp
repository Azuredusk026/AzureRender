#include "app/reporting/GameObservation.hpp"

#include "app/EngineKernel.hpp"
#include "gameplay/ProjectModule.hpp"
#include "render/SceneFrameData.hpp"
#include "runtime/PhysicsWorld.hpp"

#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace azurerender::reporting {
namespace {
nlohmann::json animationSamples(const std::vector<AnimationClipSample>& samples) {
    auto result = nlohmann::json::array();
    for (const auto& sample : samples)
        result.push_back({{"clip", sample.clip}, {"time", sample.time}, {"weight", sample.weight},
                          {"loop", sample.loop}, {"duration", sample.duration}});
    return result;
}

} // namespace

nlohmann::json animation(const NodeAnimationFrame& frame) {
    nlohmann::json result = {{"node", frame.node}, {"clip", frame.clip}, {"time", frame.time},
        {"previousClip", frame.previousClip}, {"blend", frame.blend}, {"morph", frame.morph},
        {"samples", animationSamples(frame.samples)}};
    for (const auto& current : frame.clipLayers) {
        if (!current.layer) continue;
        const auto& layer = *current.layer;
        const bool additive = layer.blendMode == AnimationClipLayerBlend::Additive;
        result["layers"].push_back({{"id", layer.id}, {"weight", current.effectiveWeight()},
            {"blendMode", additive ? "additive" : "override"}, {"state", current.state},
            {"time", current.time}, {"samples", animationSamples(current.samples)}});
        for (std::size_t i = 0; i < layer.visibilitySets.size(); ++i)
            result["layers"].back()["selections"][layer.visibilitySets[i].parameter] = current.selections.at(i);
    }
    return result;
}

namespace {
nlohmann::json observedAnimations(const PresentationRuntime* presenter) {
    auto records = nlohmann::json::array();
    if (!presenter) return records;
    for (const auto& frame : presenter->animations()) {
        auto record = animation(frame);
        const auto add = [&](const char* key, nlohmann::json value) {
            if (!value.is_null()) record[key] = std::move(value);
        };
        add("footPlant", presenter->footPlantObservation(frame.node));
        add("lookAt", presenter->lookAtObservation(frame.node));
        add("springBones", presenter->springBoneObservation(frame.node));
        records.push_back(std::move(record));
    }
    return records;
}

nlohmann::json characters(RuntimeLifecycle& runtime, const PhysicsWorld& physics) {
    auto records = nlohmann::json::array();
    auto& world = runtime.world();
    world.each<game::Character>([&](auto entity, const auto&) {
        const auto* transform = world.tryGet<ecs::TransformComponent>(entity);
        if (!transform) return;
        const auto* animator = world.tryGet<game::Animator>(entity);
        records.push_back({{"node", runtime.nodeId(entity)}, {"position", transform->translation},
            {"rotation", transform->rotation}, {"grounded", physics.grounded(entity)},
            {"velocity", physics.velocity(entity)}, {"state", animator ? animator->state : ""},
            {"playbackRate", animator ? animator->playbackRate : 0}});
        if (const auto sample = physics.movement(entity)) {
            const auto& board = sample->last;
            records.back()["movement"] = {
                {"tick", sample->tick}, {"phase", static_cast<int>(board.phase)}, {"velocity", board.velocity},
                {"acceleration", board.acceleration}, {"groundNormal", board.groundNormal},
                {"support", sample->support}, {"direction", board.directionDegrees},
                {"takeoffs", sample->takeoffs}, {"landings", sample->landings}, {"impactSpeed", sample->impactSpeed}};
        }
    });
    return records;
}

void appendBodies(nlohmann::json& data, RuntimeLifecycle& runtime) {
    auto& fixed = data["rigidBodies"] = nlohmann::json::array();
    auto& dynamic = data["dynamicBodies"] = nlohmann::json::array();
    runtime.world().each<ecs::TransformComponent, game::RigidBody>(
        [&](auto entity, const auto& transform, const auto& body) {
            if (body.kinematic)
                fixed.push_back({{"node", runtime.nodeId(entity)}, {"position", transform.translation}});
            if (body.dynamic)
                dynamic.push_back({{"node", runtime.nodeId(entity)}, {"position", transform.translation},
                                   {"rotation", transform.rotation}, {"massOverride", body.mass}});
        });
}
} // namespace

nlohmann::json observeGame(const RuntimeServices& services, std::uint64_t frame,
                           const std::array<float, 3>& position, const std::array<float, 3>& target) {
    if (!services.game || !services.runtime)
        throw std::logic_error("Game observation requires an active project");
    auto& runtime = *services.runtime;
    auto& game = *services.game;
    const auto* presenter = services.presentation;
    nlohmann::json state{{"frame", frame}, {"camera", position}, {"target", target}, {"focused", game.input().focused()}};
    state["animations"] = observedAnimations(presenter);
    state["characters"] = characters(runtime, game.physics());
    application::appendProjectObservations(runtime, state);
    state["levelRevision"] = runtime.sceneRevision();
    appendBodies(state, runtime);
    state["audioStarts"] = presenter ? presenter->audioStarts() : 0;
    const auto& interaction = game.interactionTarget();
    state["interactionTarget"] = interaction ? interaction->node : std::string{};
    state["cameraObstructed"] = game.hasCamera() && game.camera().actualDistance() < game.camera().distance() - .1F;

    auto* levels = services.levels;
    state["levelReference"] = levels ? levels->currentReference() : std::string{};
    state["loading"] = levels && levels->loading();
    state["loadError"] = levels ? levels->lastError() : std::string{};
    state["scriptErrors"] = services.scripts ? services.scripts->errors() : std::vector<std::string>{};
    state["presentationErrors"] = presenter ? presenter->errors() : std::vector<std::string>{};
    return state;
}
} // namespace azurerender::reporting

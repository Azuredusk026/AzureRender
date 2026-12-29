#pragma once
#include "ecs/World.hpp"
#include "runtime/physics/MovementBlackboard.hpp"
#include "runtime/AnimationStateMachine.hpp"
#include "scene/SurfaceContacts.hpp"
#include <cmath>

namespace azurerender {
inline void bindMovementParameters(AnimationStateMachine& graph, const ecs::World& world, ecs::Entity entity) {
    const auto* sample = world.tryGet<game::MovementBlackboard>(entity);
    if (!sample || !graph.usesGraph()) return;
    const auto write = [&](const char* key, float value) {
        if (graph.parameterMatches(key, "float")) graph.set(key, value);
    };
    const auto& velocity = sample->velocity;
    const float speed = std::hypot(velocity[0], velocity[2]);
    const float direction = sample->directionDegrees * .01745329252F;
    write("speed", speed);
    write("forwardSpeed", speed * std::cos(direction));
    write("strafe", speed * std::sin(direction));
    write("direction", sample->directionDegrees);
    write("verticalSpeed", velocity[1]);
    write("acceleration", std::hypot(sample->acceleration[0], sample->acceleration[2]));
    if (graph.parameterMatches("grounded", "bool")) graph.set("grounded", sample->grounded);
    write("slopeCosine", sample->groundNormal[1]);
    if (graph.parameterMatches("phase", "int")) graph.set("phase", static_cast<int>(sample->phase));
    if (const auto* surface = world.tryGet<scene::SurfaceMotion>(entity)) {
        if (graph.parameterMatches("sliding", "bool"))
            graph.set("sliding", surface->sliding && sample->grounded);
        write("charge", surface->charge);
    }
}
}

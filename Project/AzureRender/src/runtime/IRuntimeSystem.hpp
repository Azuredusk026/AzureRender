#pragma once
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/InputActions.hpp"
#include "runtime/RuntimeServiceRegistry.hpp"
#include "runtime/physics/PhysicsAccess.hpp"
namespace azurerender {
class GameRuntime;
struct RuntimeSystemContext {
    RuntimeLifecycle& runtime;
    InputActions& input;
    PhysicsAccess physics;
    GameRuntime& game;
    double fixedStep;
    RuntimeServiceRegistry& services() const noexcept;
};
class IRuntimeSystem {
public:
    virtual ~IRuntimeSystem() = default;
    virtual void initialize(RuntimeSystemContext&) {}
    virtual void fixedStep(RuntimeSystemContext&) = 0;
    virtual void sceneChanged(RuntimeSystemContext&) {}
    virtual void shutdown(RuntimeSystemContext&) noexcept {}
};
}

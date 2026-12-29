#include "gameplay/SharedSystems.hpp"
#include "gameplay/SystemConfiguration.hpp"
#include "runtime/GameRuntime.hpp"
#include "scene/SurfaceContacts.hpp"

#include <algorithm>
#include <cmath>

namespace azurerender::gameplay {
namespace {
using Json = nlohmann::json;
using Vec2 = std::array<float, 2>;
using Motion = scene::SurfaceMotion;

float number(const Json& config, const char* key, float fallback, float lo, float hi) {
    const float value = config.value(key, fallback);
    if (!std::isfinite(value) || value < lo || value > hi)
        throw std::invalid_argument(std::string("Surface traversal parameter out of range: ") + key);
    return value;
}

// Runs between a velocity input provider and physics. Slope hysteresis keeps
// adjacent terrain triangles from repeatedly switching the animation state.
class SurfaceTraversal final : public IRuntimeSystem {
public:
    explicit SurfaceTraversal(const Json& config) {
        fields(config, {"schemaVersion", "actor", "slide", "pulse", "chargeSeconds",
                        "slideSpeed", "startGrade", "stopGrade", "halfExtent", "crossSlopeSeconds"});
        if (!config.at("schemaVersion").is_number_integer() || config.at("schemaVersion") != 1)
            throw std::invalid_argument("Expected surface traversal version 1");
        actor_ = text(config, "actor");
        slide_ = text(config, "slide");
        pulse_ = text(config, "pulse");
        if (slide_ == pulse_) throw std::invalid_argument("Slide and pulse require distinct actions");
        chargeSeconds_ = number(config, "chargeSeconds", 1.1F, .1F, 5.F);
        speed_ = number(config, "slideSpeed", 6.F, .5F, 12.F);
        crossSlopeSeconds_ = number(config, "crossSlopeSeconds", 0.F, 0.F, 2.F);
        start_ = number(config, "startGrade", .2F, .04F, 1.F);
        stop_ = number(config, "stopGrade", .075F, 0.F, .99F);
        if (stop_ >= start_) throw std::invalid_argument("Slide stop grade must be below start grade");
        if (config.contains("halfExtent")) {
            const auto& extent = config.at("halfExtent");
            if (!extent.is_array() || extent.size() != 2)
                throw std::invalid_argument("Surface extent requires two axes");
            halfExtent_ = extent.get<Vec2>();
            for (const auto value : *halfExtent_)
                if (!std::isfinite(value) || value < 8.F || value > 10000.F)
                    throw std::invalid_argument("Surface extent out of range");
        }
    }

    void initialize(RuntimeSystemContext& c) override {
        if (!c.input.hasAction(pulse_) || !c.input.hasAction(slide_))
            throw std::invalid_argument("Unbound surface traversal action");
    }

    void fixedStep(RuntimeSystemContext& c) override {
        const auto entity = c.runtime.entity(actor_);
        auto& world = c.runtime.world();
        const auto* actor = world.tryGet<game::Character>(entity);
        const auto* pose = world.tryGet<ecs::TransformComponent>(entity);
        if (!actor || !pose) return; // A project can also open a non-character level.
        if (!actor->inertialMovement)
            throw std::invalid_argument("Surface traversal requires an inertial actor");
        const auto staged = c.game.motions().find(entity);
        if (staged == c.game.motions().end())
            throw std::invalid_argument("Surface traversal requires a preceding movement provider");
        auto move = staged->second;
        if (!world.has<Motion>(entity)) world.addComponent(entity, Motion{});
        auto& motion = *world.tryGet<Motion>(entity);
        const auto* sample = world.tryGet<game::MovementBlackboard>(entity);
        const bool supported = sample && sample->grounded && !move.jump;
        const Vec2 position{pose->translation[0], pose->translation[2]};
        const float dt = static_cast<float>(c.fixedStep);
        advancePulse(motion, position, c.input, supported && actor->controlled, dt);
        if (!move.velocity || !move.steer || !actor->controlled) {
            motion.sliding = false;
            return;
        }

        const float length = std::hypot(move.x, move.z);
        float grade = 0.F;
        if (supported && length > .1F) {
            const auto& n = sample->groundNormal;
            grade = (n[0] * move.x + n[2] * move.z) / (std::max(.1F, n[1]) * length);
        }
        motion.sliding = supported && length > .1F && motion.charge == 0.F &&
                         (c.input.down(slide_) || grade >= (motion.sliding ? stop_ : start_));
        if (motion.sliding) {
            const float speed = speed_ * std::clamp(.8F + grade, .55F, 1.35F);
            const auto& n = sample->groundNormal;
            // Project gravity onto the cross-track axis. Lateral drag limits
            // the drift velocity and leaves the input direction authoritative.
            const float sideX = -move.z / length, sideZ = move.x / length;
            const float gravity = 9.81F * n[1] * (sideX * n[0] + sideZ * n[2]);
            const float drift = std::clamp(gravity * crossSlopeSeconds_, -.32F * speed, .32F * speed);
            const float multiplier = std::sqrt(speed * speed - drift * drift) / length;
            move.x = move.x * multiplier + sideX * drift;
            move.z = move.z * multiplier + sideZ * drift;
        } else if (motion.charge > 0) {
            move.x = move.z = 0;
        }
        if (halfExtent_) {
            // Slow only the outward component. Tangential travel and the return
            // direction remain available, including at the corner of the chart.
            const auto limit = [](float& speed, float coord, float extent) {
                if (speed * coord > 0)
                    speed *= std::clamp((extent - std::abs(coord)) / 3.F, 0.F, 1.F);
            };
            limit(move.x, position[0], (*halfExtent_)[0]);
            limit(move.z, position[1], (*halfExtent_)[1]);
        }
        c.game.move(entity, move);
    }

    void shutdown(RuntimeSystemContext& c) noexcept override {
        auto& world = c.runtime.world();
        const auto entity = c.runtime.entity(actor_);
        if (world.has<Motion>(entity)) world.removeComponent<Motion>(entity);
    }

private:
    void advancePulse(Motion& state, Vec2 position, const InputActions& input, bool active, float dt) const {
        if (state.pulseStrength > 0) {
            state.pulseAge += dt;
            if (state.pulseAge > 2.F) state.pulseStrength = 0;
        }
        if (!input.focused() || !active) {
            state.charge = 0;
        } else if (input.down(pulse_)) {
            state.charge = std::min(1.F, state.charge + dt / chargeSeconds_);
        } else if (state.charge > 0 || input.pressed(pulse_)) {
            state.pulseCenter = position;
            state.pulseAge = 0;
            state.pulseStrength = .3F + .7F * state.charge;
            state.charge = 0;
        }
    }

    std::string actor_, slide_, pulse_;
    float speed_, start_, stop_, chargeSeconds_, crossSlopeSeconds_;
    std::optional<Vec2> halfExtent_;
};
} // namespace

std::unique_ptr<IRuntimeSystem> surfaceTraversalSystem(const nlohmann::json& config) {
    return std::make_unique<SurfaceTraversal>(config);
}
} // namespace azurerender::gameplay

#include "animation/FootPlantSurface.hpp"
#include "gameplay/SharedSystems.hpp"
#include "runtime/GameRuntime.hpp"
#include "scene/SurfaceContacts.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
using Motion = scene::SurfaceMotion;

void check(bool valid, const char* why) {
    if (!valid) throw std::runtime_error(why);
}

template<class F> void rejects(F action) {
    try { action(); } catch (const std::exception&) { return; }
    throw std::runtime_error("Invalid surface setup accepted");
}

const Json controls{{"schemaVersion", 1}, {"actor", "runner"}, {"slide", "glide"},
                    {"pulse", "push"}, {"halfExtent", {60, 55}}, {"crossSlopeSeconds", .7}};

void install(RuntimeLifecycle& runtime) {
    game::Character character;
    character.inertialMovement = true;
    runtime.world().addComponent(runtime.entity("runner"), character);
}

void support() {
    using namespace foot_plant;
    for (int hz : {30, 60, 120}) {
        FootPlantState leg;
        for (int i = 1; i <= hz / 10; ++i) {
            const Vector3 next{float(i) / hz, 1, 0};
            const auto t = movingSupport(leg, next, 1.F, 1. / hz, .1F);
            check(t && t->position == next && t->weight > 0, "Slide follows the current ankle");
            if (i == 1) check(t->weight < .12F, "Inertial swing leg snapped down");
        }
        check(leg.weight > .999F, "Slide response depends on frame rate");
        const auto low = movingSupport(leg, Vector3{}, .4F, 1. / hz, .1F);
        check(low && low->weight < .17F, "Contact phase limit ignored");
        check(!movingSupport(leg, {}, 1.F, 1. / hz, .1F) && leg.weight == 0, "Missed probe retains weight");
    }
    const Vector3 hit{0, .15F, -.2F}, n{0, .8F, .6F};
    check(soleTouches(hit, .01F, n, {0, .16F, -.2F}, {0, .08F, 0}), "Heel on slope was missed");
    check(soleTouches(hit, .01F, n, {0, .23F, -.2F}, {0, .01F, 0}), "Load moved to forefoot");
    check(!soleTouches(hit, .01F, n, {0, .23F, -.2F}, {0, .09F, 0}), "Airborne sole stamped");
}

void traversal() {
    SceneDocument doc;
    doc.nodes.push_back({"runner"});
    RuntimeLifecycle runtime;
    runtime.loadScene(doc);
    install(runtime);
    runtime.start();
    SystemRegistry registry;
    gameplay::registerSharedSystems(registry);
    registry.create("camera", Json{{"mode","follow"}, {"slopePitchLimit",25}});
    rejects([&] { registry.create("camera", Json{{"mode","orbit"}, {"slopePitchLimit",15}}); });
    for (const float invalid : {-1.F,46.F})
        rejects([&] { registry.create("camera", Json{{"slopePitchLimit",invalid}}); });
    Json config{{"schemaVersion", 1}, {"input", {{"glide", {67}}, {"push", {32}}}},
                {"systems", Json::array({{{"id", "surface-traversal"}, {"config", controls}}})}};
    rejects([&] { auto bad = config; bad["input"].erase("glide"); GameRuntime game(runtime, registry, bad); });
    for (const auto& patch : {Json{{"schemaVersion", 2}}, Json{{"startGrade", .05}},
                              Json{{"slideSpeed", 1.e3}}, Json{{"slide", "push"}},
                              Json{{"crossSlopeSeconds", -.1}}, Json{{"crossSlopeSeconds", 2.1}},
                              Json{{"halfExtent", {5, 4}}}, Json{{"unknown", true}}}) {
        auto bad = controls;
        bad.update(patch);
        rejects([&] { registry.create("surface-traversal", bad); });
    }

    auto& world = runtime.world();
    auto actor = runtime.entity("runner");
    {
        GameRuntime game(runtime, registry, config);
        game::MovementBlackboard support;
        support.grounded = true;
        game.setBeforeStep([&](double) {
            actor = runtime.entity("runner");
            world.addComponent(actor, support);
            game.stageMotion(actor, {0, -2.25F, false, true, true});
        });
        const auto tick = [&]() {
            game.advance(1. / 60);
            return *world.tryGet<Motion>(actor);
        };
        check(!tick().sliding && game.motions().at(actor).z == -2.25F, "Flat walk");
        support.groundNormal = {0, .96F, -.28F};
        check(tick().sliding && game.motions().at(actor).z < -5, "Downhill assist");
        support.groundNormal = {.36F, .8F, -.48F};
        tick();
        const auto right = game.motions().at(actor);
        check(right.x > 1 && right.z < -6 && std::abs(std::hypot(right.x,right.z)-8.1F) < .001F,
              "Downslope drift must preserve slide speed and player steering");
        support.groundNormal[0] = -.36F;
        tick();
        check(std::abs(game.motions().at(actor).x+right.x) < .001F, "Cross-slope pull is not symmetric");
        support.groundNormal = {0, .99F, -.12F};
        check(tick().sliding, "Slope hysteresis");
        support.groundNormal = {0, .96F, .28F};
        check(!tick().sliding, "Climb releases slide");
        game.input().key(67, true);
        check(tick().sliding, "Manual glide");
        support.grounded = false;
        check(!tick().sliding, "No airborne groove");
        game.input().key(67, false);
        support.grounded = true;
        auto& location = world.tryGet<ecs::TransformComponent>(actor)->translation;
        location = {1, 0, -54};
        check(!tick().sliding && game.motions().at(actor).z > -1, "Soft chart boundary");
        game.input().key(32, true);
        for (int i = 0; i != 80; ++i) tick();
        check(tick().charge == 1 && game.motions().at(actor).z == 0, "Stationary full charge");
        game.input().key(32, false);
        const auto release = tick();
        check(release.pulseStrength == 1 && release.charge == 0 && release.pulseAge == 0, "Release");
        location[0] = 2;
        const auto next = tick();
        check(next.pulseCenter[0] == 1 && next.pulseAge > 0, "Pulse stays at release position");
        runtime.pause();
        check(tick().pulseAge == next.pulseAge, "Pause preserves pulse phase");
        runtime.resume();
        for (int i = 0; i != 125; ++i) tick();
        check(tick().pulseStrength == 0, "Pulse retirement");
        game.input().key(32, true);
        tick();
        game.input().setFocused(false);
        check(tick().pulseStrength == 0, "Focus loss cancels charge");
        game.input().setFocused(true);
        runtime.replaceScene(doc, install);
        check(tick().charge == 0 && tick().pulseStrength == 0, "Clean scene state");
    }
    check(!world.has<Motion>(actor), "Shutdown releases transient component");
}
} // namespace

int main() {
    try {
        support();
        traversal();
        std::cout << "Surface traversal and lifecycle passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

#include "render/features/strands/StrandFrame.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/GameRuntime.hpp"
#include "scene/MaterialEmission.hpp"

#include <iostream>
#include <limits>

namespace {
using namespace azurerender::strands;
using azurerender::internal::Matrix4;
void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }

void publication() {
    using namespace azurerender;
    using Settings = scene::MeshStrands;
    using Light = scene::MaterialEmission;
    const auto& registry = runtimeComponentRegistry();
    const auto fur = registry.defaults(Settings::kTypeId);
    auto glow = registry.defaults(Light::kTypeId);
    glow["data"] = {{"targetNode","ball"},{"slot","lamp"},{"gain",.3F}};
    SceneDocument original;
    auto& node = original.nodes.emplace_back();
    node.id = "ball";
    node.renderComponents = registry.projectRenderComponents({{Settings::kTypeId,fur},{Light::kTypeId,glow}});
    RuntimeLifecycle runtime;
    runtime.loadScene(original);
    auto& world = runtime.world();
    auto e = runtime.entity("ball");
    registry.install(Settings::kTypeId, world, e, fur);
    registry.install(Light::kTypeId, world, e, glow);
    runtime.start();
    GameRuntime game(runtime);
    RuntimeSceneSnapshotCache cache;
    SceneDocument doc;
    game.renderScene(doc,cache);
    const auto first = doc.nodes.front().renderComponents;
    world.tryGet<Settings>(e)->brush = {.25F,.75F,.6F};
    world.tryGet<Settings>(e)->view = 3;
    world.tryGet<Light>(e)->gain = 2.F;
    game.renderScene(doc,cache);
    const auto second = doc.nodes.front().renderComponents;
    check(first != second && first->get<Settings>()->view == 0, "Overwrote retained render data");
    check(second->get<Settings>()->brush[0] == .25F && second->get<Light>()->gain == 2.F &&
          second->envelopes.at(Settings::kTypeId).at("data").at("view") == 3, "Lost simultaneous controls");
    check(game.renderScene().nodes.front().renderComponents->get<Settings>()->view == 3, "Uncached snapshot mismatch");
    game.renderScene(doc,cache);
    check(doc.nodes.front().renderComponents == second, "Republished unchanged settings");
    registry.remove(Settings::kTypeId,world,e);
    game.renderScene(doc,cache);
    check(!doc.nodes.front().renderComponents->get<Settings>() &&
          doc.nodes.front().renderComponents->get<Light>()->gain == 2.F, "Control removal broke another component");
}

void simulatedSteps(unsigned fps) {
    Matrix4 m{};
    History h = advance({}, .018, 17, m).next;
    unsigned count = 0;
    for (unsigned i = 1; i <= fps * 5; ++i) {
        m[12] = static_cast<float>(i);
        const auto s = advance(h, .018 + double(i) / fps, 17, m);
        check(!s.reset && s.next.buffer != h.buffer && s.next.valid, "Unexpected history reset or alias");
        check(s.next.model[12] == (s.steps ? m[12] : h.model[12]), "Lost motion between ticks");
        count += s.steps;
        h = s.next;
    }
    check(count == 600, "Fixed-step count varies with frame rate");
}

void depthWeights() {
    DepthRange d;
    auto mvp = azurerender::scene::identityMatrix();
    check(d.coefficients()[1] == 0, "Empty depth range");
    d.include(mvp, {0, 0, 0, .5F});
    check(d.coefficients()[1] == 0, "Flat depth range");
    mvp[11] = -1.F;
    d.include(mvp, {0, 0, 2, 1});
    d.include(mvp, {0, 0, -2, 1});
    const auto p = d.coefficients();
    check(d.nearest == 1 && d.farthest == 3 && p[0] > 1 && p[0] < 3 && p[1] > 0, "Visibility range");
    DepthRange scaled;
    mvp[15] = 12.F;
    scaled.include(mvp, {0, 0, 0, .5F});
    scaled.include(mvp, {0, 0, -4, 1});
    const auto q = scaled.coefficients();
    check(std::abs((p[0] - 1) * p[1] - (q[0] - 12) * q[1]) < 1.e-5F, "Scale-dependent depth bias");
}
}

int main() {
    try {
        publication();
        depthWeights();
        for (auto fps : {24, 30, 50, 60, 120, 144, 240}) simulatedSteps(fps);
        const auto first = advance({}, 2., 12, {});
        check(first.reset && !first.steps, "Initial frame reads uninitialized history");
        const auto& previous = first.next;
        const auto abandoned = advance(previous, 2.05, 12, {});
        const auto retry = advance(previous, 2.05, 12, {});
        check(abandoned.next.buffer == retry.next.buffer && retry.steps == 6, "Repeated recording advanced the guide clock");
        check(!advance(previous, 2., 12, {}).steps, "Paused frame stepped");
        check(advance(previous, 2.11, 12, {}).reset && advance(previous, 1.99, 12, {}).reset &&
              advance(previous, 2.01, 13, {}).reset, "Stale motion after a cut");
        bool rejected = false;
        try { advance(previous, std::numeric_limits<double>::quiet_NaN(), 12, {}); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Invalid time");
        std::cout << "Strand clock and history checks passed\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}

#include "app/CommandLine.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "render/FeatureSettingsBag.hpp"
#include "render/RenderContext.hpp"
#include "render/UniversalFrameData.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/camera/GameCameraService.hpp"
#include "../support/FourNodeOrders.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace azurerender;
using Type = CameraRenderType;
using Ids = std::vector<CameraId>;

void check(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

template<class Action> void rejects(Action action, std::string_view why) {
    try { action(); }
    catch (const std::invalid_argument& error) {
        if (std::string_view(error.what()).find(why) == std::string_view::npos) throw;
        return;
    }
    throw std::runtime_error("Expected camera error: " + std::string(why));
}

CameraRenderRequest make(const char* id, Type type = Type::Base, int priority = 0,
                         std::uint64_t target = 0, Ids dependencies = {}) {
    CameraRenderRequest request;
    request.cameraId = id;
    request.renderType = type;
    request.priority = priority;
    request.targetHandle = target;
    request.dependsOn = std::move(dependencies);
    return request;
}

Ids ids(const CameraStack& stack) {
    Ids result;
    for (const auto& camera : stack.ordered) result.push_back(camera.cameraId);
    return result;
}

void checkCycle(std::string_view message, const test::FourNodeOrders& graph) {
    constexpr std::string_view prefix = "Camera dependency cycle: ";
    check(message.substr(0, prefix.size()) == prefix, "Missing camera cycle description");
    message.remove_prefix(prefix.size());
    check(message.size() >= 11 && message.front() == message.back(), "Camera cycle is not closed");
    std::array<bool, 4> seen{};
    while (message.size() > 1) {
        check(message.size() >= 6 && message.substr(1, 4) == " -> ", "Malformed dependency chain");
        const auto a = static_cast<unsigned>(message[0] - 'a');
        const auto b = static_cast<unsigned>(message[5] - 'a');
        check(a < seen.size() && b < seen.size() && !seen[a] && graph.before[b][a],
              "Cycle includes a repeated or unrelated camera");
        seen[a] = true;
        message.remove_prefix(5);
    }
}

void checkCameraOrder(const test::FourNodeOrders& input, Type type, bool reverse) {
    const bool overlay = type == Type::Overlay;
    constexpr std::array<std::int64_t, 4> priorities{INT64_MAX, INT64_MIN, 7, 7};
    constexpr std::array<const char*, 4> names{"a", "b", "c", "d"};
    CameraRegistry registry;
    if (overlay) registry.submit(make("main"));
    for (auto i : input.nodes) {
        const auto n = reverse ? 3 - i : i;
        auto camera = make(names[n], type, 0, overlay ? 0 : n + 1);
        camera.priority = priorities[n];
        camera.volumeMask = 1u << (28 + n);
        for (auto p : input.nodes) {
            if (!input.before[p][n]) continue;
            camera.dependsOn.push_back(names[p]);
            if (reverse) camera.dependsOn.push_back(names[p]);
        }
        registry.submit(std::move(camera));
    }
    if (input.valid.empty()) {
        try { (void)registry.resolve(); }
        catch (const std::invalid_argument& error) { return checkCycle(error.what(), input); }
        throw std::runtime_error("Accepted a cyclic camera stack");
    }

    const auto earlier = [&](auto a, auto b) {
        if (priorities[a] == priorities[b]) return a < b;
        return overlay ? priorities[a] < priorities[b] : priorities[a] > priorities[b];
    };
    const auto& best = *std::min_element(input.valid.begin(), input.valid.end(), [&](const auto& a, const auto& b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), earlier);
    });
    const auto stack = registry.resolve();
    registry.clear();
    const auto offset = overlay ? 1u : 0u;
    check(stack.ordered.size() == best.size() + offset, "Wrong camera count");
    for (auto i : input.nodes) {
        const auto& camera = stack.ordered[i + offset];
        const auto n = best[i];
        check(camera.cameraId == names[n] && camera.volumeMask == (1u << (28 + n)) &&
              camera.targetHandle == (overlay ? 0 : n + 1), "Camera order or output metadata changed");
    }
}

void topology() {
    std::vector<CameraRenderRequest> inputs{
        make("hud", Type::Overlay, 40, 0, {"glass", "main"}),
        make("map", Type::TargetTexture, 10, 9, {"mirror"}),
        make("mirror", Type::TargetTexture, 1, 7),
        make("side", Type::TargetTexture, 3, 8),
        make("main", Type::Base, 8, 0, {"map", "mirror"}),
        make("reserve", Type::Base, 8), make("glass", Type::Overlay, 60),
        make("back", Type::Overlay, 5), make("hidden", Type::Overlay, 90)};
    inputs.front().baseCamera = "main";
    inputs.back().baseCamera = "reserve";
    const Ids expected{"side", "mirror", "map", "main", "back", "glass", "hud"};
    CameraRegistry registry;
    for (unsigned i = 0; i < inputs.size(); ++i) {
        registry.clear();
        std::rotate(inputs.begin(), inputs.begin() + 1, inputs.end());
        for (const auto& camera : inputs) registry.submit(camera);
        const auto plan = registry.resolve();
        check(ids(plan) == expected && ids(registry.resolve()) == expected, "Order depends on registration");
        check(plan.base() && plan.base()->cameraId == "main" && plan.ordered[4].baseCamera == "main",
              "Tie or implicit overlay parent lost");
    }
    const auto retained = registry.resolve();
    registry.clear();
    check(registry.resolve().ordered.empty() && !registry.primary() && ids(retained) == expected,
          "A captured stack refers to the next frame");
    registry.submit(make("isolated", Type::TargetTexture, 0, 12));
    const auto isolated = registry.resolve();
    check(isolated.ordered.size() == 1 && !isolated.base(), "Offscreen work requires a display");
}

void errors() {
    const auto order = [](std::initializer_list<CameraRenderRequest> items) {
        CameraRegistry registry;
        for (const auto& item : items) registry.submit(item);
        return registry.resolve();
    };
    rejects([&] { order({make("")}); }, "Empty camera id");
    rejects([&] { order({make("a"), make("a")}); }, "Duplicate camera id");
    rejects([&] { order({make("a", Type::TargetTexture)}); }, "target handle");
    rejects([&] { order({make("a", Type::Overlay)}); }, "no base");
    rejects([&] { order({make("b", Type::Base, 1, 0, {"missing"})}); }, "missing active camera missing");
    rejects([&] { order({make("a", Type::TargetTexture, 1, 6), make("b", Type::TargetTexture, 2, 6)}); },
            "also written by a");
    rejects([&] { order({make("a"), make("b", Type::TargetTexture, 1, 6, {"a"})}); }, "phase inversion");
    rejects([&] { order({make("self", Type::Base, 0, 0, {"self"})}); }, "self -> self");
    rejects([&] {
        order({make("downstream", Type::Base, 1, 0, {"x"}),
               make("x", Type::TargetTexture, 0, 5, {"y"}), make("y", Type::TargetTexture, 0, 6, {"x"})});
    }, "cycle: x -> y -> x");
    rejects([&] {
        order({make("main"), make("a", Type::Overlay, 0, 0, {"b"}), make("b", Type::Overlay, 0, 0, {"a"})});
    }, "cycle: a -> b -> a");
    auto invalid = make("layer", Type::Overlay);
    invalid.baseCamera = "unknown";
    rejects([&] { order({invalid, make("main")}); }, "invalid base camera unknown");
    struct Broken final : ICameraSource {
        void collect(const Submit& submit) const override {
            submit(make("new"));
            submit(make("prior"));
        }
    };
    CameraRegistry registry;
    registry.submit(make("prior"));
    rejects([&] { registry.registerSource(Broken{}); }, "Duplicate camera");
    registry.submit(make("new", Type::Overlay));
    check(ids(registry.resolve()) == Ids{"prior", "new"}, "Rejected source was partially installed");
}

void perCameraShadowRange() {
    const auto& components = runtimeComponentRegistry();
    ecs::World world;
    RenderSettings base;
    base.shadow.cascadeFractions.four = std::array<float, 3>{.1F, .3F, .7F};
    auto request = make("near-mirror", Type::TargetTexture, 0, 21);
    auto& view = request.camera.view;
    view.nearPlane = 1;
    view.farPlane = 9;
    const auto mirror = resolveCameraSettings(request, base, world, components, 0);
    validateRenderSettings(mirror);
    check(mirror.shadowDistance == 9 && base.shadowDistance == 100,
          "A short reflection must clip its shadow range independently");

    request.renderType = Type::Overlay;
    request.targetHandle = 0;
    base.shadowDistance = .5F;
    const auto overlay = resolveCameraSettings(request, base, world, components, 0);
    validateRenderSettings(overlay);
    check(overlay.shadowDistance > view.nearPlane && overlay.shadowDistance < view.farPlane,
          "A distant near plane must leave room for shadow cascades");
    base.shadowDistance = 6;
    check(resolveCameraSettings(request, base, world, components, 0).shadowDistance == 6,
          "An interior shadow distance must survive lens selection");

    base.shadow.cascadeFractions = {};
    base.shadowDistance = .5F;
    view.farPlane = std::nextafter(view.nearPlane, 2.F);
    const auto narrow = resolveCameraSettings(request, base, world, components, 0);
    validateRenderSettings(narrow);
    check(narrow.shadowDistance == view.farPlane, "A rounded shadow margin collapsed the clip range");
    view.farPlane = view.nearPlane;
    rejects([&] { (void)resolveCameraSettings(request, base, world, components, 0); }, "camera projection");
}

void sceneAndViewport() {
    const auto& components = runtimeComponentRegistry();
    constexpr auto id = "azure.camera-output";
    auto output = components.defaults(id);
    check(output["data"]["renderType"] == "base" && output["data"]["volumeMask"] == UINT32_MAX,
          "Ordinary cameras must inherit all layers");
    rejects([&] { components.validateComposition({{id, output}}); }, "missing component azure.camera");
    output["data"]["renderType"] = "target-texture";
    rejects([&] { components.validate(id, output); }, "named target");
    output["data"]["target"] = "lake";
    output["data"]["rendererId"] = "reflection";
    output["data"]["volumeMask"] = 2;
    SceneDocument document;
    document.nodes = {{"base", "Base"}, {"mirror", "Mirror", "base"}, {"hud", "Hud"}};
    document.nodes[0].translation = {2, 4, 6};
    document.nodes[1].translation = {1, 0, 0};
    RuntimeLifecycle runtime;
    runtime.loadScene(document);
    auto& world = runtime.world();
    for (const auto& node : document.nodes) {
        auto camera = game::GameCamera{};
        camera.priority = node.id == "base" ? 1 : 50;
        if (node.id == "mirror") camera.farPlane = 9;
        world.addComponent(runtime.entity(node.id), camera);
    }
    components.install(id, world, runtime.entity("mirror"), Json::parse(output.dump()));
    check(components.encode(id, world, runtime.entity("mirror")) == output, "Output did not round-trip");
    auto overlay = components.defaults(id);
    overlay["data"]["renderType"] = "overlay";
    overlay["data"]["baseCamera"] = "base";
    overlay["data"]["inputCamera"] = "mirror";
    overlay["data"]["volumeMask"] = 0;
    components.install(id, world, runtime.entity("hud"), overlay);
    const auto scene = document.renderDescription();
    const auto single = resolveGameCamera(runtime, scene);
    check(single.node == "base" && single.view, "Display selected an offscreen camera or overlay");

    CameraRegistry registry;
    rejects([&] { registry.registerSource(GameCameraSource(runtime, scene)); }, "Unbound camera target: lake");
    check(!registry.primary(), "Missing texture target published a partial source");
    CameraTargetBindings bindings{{"lake", 42}};
    registry.registerSource(GameCameraSource(runtime, scene, nullptr, &bindings));
    bindings.clear();
    const auto stack = registry.resolve();
    check(ids(stack) == Ids{"mirror", "base", "hud"}, "ECS outputs are not in stack order");
    const auto& mirror = stack.ordered.front();
    check(mirror.rendererId == "reflection" && mirror.targetHandle == 42 && mirror.volumeMask == 2 &&
          mirror.camera.view.position == std::array<float,3>{3,4,6}, "Camera routing or parent transform lost");

    const auto effect = world.createEntity();
    ecs::PostProcessVolumeComponent volume;
    volume.enabled = true;
    volume.layer = 1;
    volume.channelMask = 0;
    world.addComponent(effect, volume);
    ScreenLensSettings lens;
    lens.rain = 1;
    world.addComponent(effect, lens);
    RenderSettings base;
    const auto wet = resolveCameraSettings(mirror, base, world, components, 0);
    const auto dry = resolveCameraSettings(stack.ordered.back(), base, world, components, 0);
    check(wet.lens.rain == 1 && wet.featureSettings && !dry.featureSettings && dry.lens.rain == 0 &&
          base.lens.rain == 0 && wet.cameraView->position == mirror.camera.view.position, "Volume leaked across cameras");
    RenderContext host;
    SceneFrameData frame;
    UniversalFrameData data;
    RenderGraphBlackboard first, second;
    frame.camera = mirror.camera;
    frame.renderSettings = &wet;
    data.update(frame);
    data.publish(host.viewContext(), host.frameContext(first), {});
    frame.camera = stack.ordered.back().camera;
    frame.renderSettings = &dry;
    data.update(frame);
    data.publish(host.viewContext(), host.frameContext(second), {});
    check(first.require(universal::camera).featureSettings == wet.featureSettings &&
          !second.require(universal::camera).featureSettings &&
          first.require(universal::shadows).distance == 9 &&
          second.require(universal::shadows).distance == base.shadowDistance &&
          first.require(universal::camera).camera.view.position == mirror.camera.view.position,
          "Camera stack did not preserve independent frame contracts");

    ViewportCameraSource viewport;
    viewport.diagnostic = parseCommandLine({"--qa-camera", "scene", "--qa-camera-pose",
                                            "2", "3", "-4", "0", "1", "-5", "40"}).options.qaCameraPose;
    registry.registerSource(viewport);
    const auto diagnostic = registry.resolve();
    check(ids(diagnostic) == Ids{"mirror", "@viewport/qa"}, "A diagnostic inherited another base's overlay");
    check(selectRenderCamera({}, viewport.diagnostic, {}).source == RenderCameraSource::Diagnostic,
          "Explicit diagnostic pose was relabeled as gameplay");
    viewport.editor = CameraViewDescriptor{};
    const auto selected = selectRenderCamera(viewport.editor, viewport.diagnostic, {});
    check(selected.source == RenderCameraSource::SceneView, "Editor override lost its legacy precedence");
    registry.clear();
    world.tryGet<game::GameCamera>(runtime.entity("mirror"))->enabled = false;
    registry.registerSource(GameCameraSource(runtime, scene));
    rejects([&] { (void)registry.resolve(); }, "missing active camera mirror");
}
} // namespace

int main() try {
    topology();
    errors();
    perCameraShadowRange();
    sceneAndViewport();
    azurerender::test::forEachFourNodeGraph([](const auto& input) {
        for (const auto type : {Type::TargetTexture, Type::Overlay})
            for (const auto reverse : {false, true}) checkCameraOrder(input, type, reverse);
    });
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

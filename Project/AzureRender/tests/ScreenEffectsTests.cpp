#include "support/Check.hpp"
#include "runtime/ScreenEffects.hpp"
#include "runtime/ScreenBlur.hpp"
#include "runtime/GameRuntime.hpp"
#include "scene/MaterialEmission.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/AssetDatabase.hpp"
#include "ecs/World.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {

using namespace azurerender;
namespace fs = std::filesystem;

void checkEmissionPublication() {
    using Control = scene::MaterialEmission;
    const auto& registry = runtimeComponentRegistry();
    auto envelope = registry.defaults(Control::kTypeId);
    envelope["data"] = {{"targetNode", "fixture"}, {"slot", "lens"}, {"gain", 0.F}};
    SceneDocument authored;
    auto& node = authored.nodes.emplace_back();
    node.id = "owner";
    node.renderComponents = registry.projectRenderComponents({{Control::kTypeId, envelope}});
    RuntimeLifecycle runtime;
    runtime.loadScene(authored);
    auto& world = runtime.world();
    const auto entity = runtime.entity("owner");
    registry.install(Control::kTypeId, world, entity, envelope);
    runtime.start();
    GameRuntime game(runtime);
    RuntimeSceneSnapshotCache cache;
    SceneDocument frame;
    game.renderScene(frame, cache);
    const auto before = frame.nodes.front().renderComponents;
    AZURE_TEST_CHECK(before->get<Control>()->gain == 0.F);
    AZURE_TEST_CHECK(!before->get<Control>()->playColorTrack && before->get<Control>()->trackStartSeconds == 0.F);
    world.tryGet<Control>(entity)->gain = .75F;
    game.renderScene(frame, cache);
    const auto updated = frame.nodes.front().renderComponents;
    AZURE_TEST_CHECK(updated != before && updated->get<Control>()->gain == .75F);
    AZURE_TEST_CHECK(updated->envelopes.at(Control::kTypeId).at("data").at("gain") == .75F);
    AZURE_TEST_CHECK(game.renderScene().nodes.front().renderComponents->get<Control>()->gain == .75F);
    game.renderScene(frame, cache);
    AZURE_TEST_CHECK(frame.nodes.front().renderComponents == updated);
    world.tryGet<Control>(entity)->playColorTrack = true;
    game.renderScene(frame, cache);
    const auto enabled = frame.nodes.front().renderComponents;
    AZURE_TEST_CHECK(enabled != updated && enabled->get<Control>()->playColorTrack &&
                     !updated->get<Control>()->playColorTrack);
    world.tryGet<Control>(entity)->trackStartSeconds = 12.5F;
    game.renderScene(frame, cache);
    const auto shifted = frame.nodes.front().renderComponents;
    AZURE_TEST_CHECK(shifted != enabled && enabled->get<Control>()->trackStartSeconds == 0.F);
    AZURE_TEST_CHECK(shifted->envelopes.at(Control::kTypeId).at("data").at("trackStartSeconds") == 12.5F);
    AZURE_TEST_CHECK(shifted->get<Control>()->playColorTrack && shifted->get<Control>()->gain == .75F);
    world.tryGet<Control>(entity)->gain = 0.F;
    game.renderScene(frame, cache);
    AZURE_TEST_CHECK(frame.nodes.front().renderComponents->get<Control>()->gain == 0.F);
    registry.remove(Control::kTypeId, world, entity);
    game.renderScene(frame, cache);
    AZURE_TEST_CHECK(!frame.nodes.front().renderComponents->get<Control>());
    AZURE_TEST_CHECK(before->get<Control>()->gain == 0.F && updated->get<Control>()->gain == .75F);
}

void checkSceneBlur() {
    const auto& registry = runtimeComponentRegistry();
    registry.validateWrite(ScreenBlur::kTypeId, "radius", 2.6F);
    registry.validateWrite(ScreenBlur::kTypeId, "weight", 0.6F);
    for (const auto* field : {"radius", "weight"}) {
        for (float bad : {-.1F, 13.F}) {
            bool rejected = false;
            try { registry.validateWrite(ScreenBlur::kTypeId, field, bad); }
            catch (const std::exception&) { rejected = true; }
            AZURE_TEST_CHECK(rejected);
        }
    }
    bool excessive = false;
    try { registry.validateWrite(ScreenBlur::kTypeId, "weight", 1.01F); }
    catch (const std::exception&) { excessive = true; }
    AZURE_TEST_CHECK(excessive);
    ecs::World world;
    const ScreenLensSettings authored{.2F, .3F, 7.F, 4.F, 2.F, true};
    auto frame = authored;
    AZURE_TEST_CHECK(!applyScreenBlur(nullptr, frame) && !applyScreenBlur(&world, frame));
    auto id = world.createEntity();
    world.addComponent(id, ScreenBlur{2.6F, 0.F});
    AZURE_TEST_CHECK(!applyScreenBlur(&world, frame) && frame.radius == 7.F);
    for (float weight : {.6F, .4F, .8F, .5F, .8F, 0.F}) {
        world.tryGet<ScreenBlur>(id)->weight = weight;
        frame = authored;
        AZURE_TEST_CHECK(applyScreenBlur(&world, frame) == (weight > 0.F));
        AZURE_TEST_CHECK(frame.radius == (weight > 0.F ? 2.6F * weight : authored.radius));
        AZURE_TEST_CHECK(frame.rain == .2F && frame.ripple == .3F && frame.weatherFirst &&
                         frame.focus == authored.focus && frame.range == authored.range);
    }
    world.tryGet<ScreenBlur>(id)->weight = .4F;
    world.addComponent(world.createEntity(), ScreenBlur{2.F, .8F});
    AZURE_TEST_CHECK(applyScreenBlur(&world, frame) && frame.radius == 1.6F);
}

void checkSignal() {
    const auto& registry = runtimeComponentRegistry();
    constexpr const auto* type = ScreenSignal::kTypeId;
    auto envelope = registry.defaults(type);
    registry.validate(type, envelope);
    registry.validateWrite(type, "ratio", .1F);
    auto& data = envelope.at("data");
    data["ratio"] = .1F;
    for (const auto* slot : {"ramp", "ramp2", "flow", "timeline"})
        data[slot] = std::string("assets:/") + slot + ".png";
    registry.validate(type, envelope);
    auto invalid = [&](const char* field, const auto& value) {
        auto bad = envelope;
        bad.at("data").at(field) = value;
        try { registry.validate(type, bad); }
        catch (const std::exception&) { return true; }
        return false;
    };
    for (const auto* slot : {"ramp", "ramp2", "flow", "timeline"})
        AZURE_TEST_CHECK(invalid(slot, ""));
    AZURE_TEST_CHECK(invalid("ratio", 1.01F) && invalid("unstable", -.1F) &&
                     invalid("length", -1.01F) && invalid("dotScale", 0) && invalid("speed", 129));

    ecs::World world;
    ScreenEffectResolver resolver;
    auto a = world.createEntity(), b = world.createEntity();
    ScreenSignal value;
    value.unstable = 1;
    value.length = -.2F;
    value.dotScale = 29.71F;
    value.color = {.2F, .3F, .4F};
    value.color2 = {.5F, .6F, .7F};
    world.addComponent(a, value);
    AZURE_TEST_CHECK(!resolver.resolve(&world, nullptr, 0).signal);
    world.tryGet<ScreenSignal>(a)->ratio = .1F;
    value.ratio = .1F;
    value.length = .8F;
    world.addComponent(b, value);
    game::ScreenBlackout blackout;
    blackout.ratio = .8F;
    world.addComponent(b, blackout);
    const auto selected = resolver.resolve(&world, nullptr, 3.F);
    const std::array<float, 12> expected{3.F, .1F, 1.F, -.2F, 29.71F, 12.F, .2F, .3F, .4F, .5F, .6F, .7F};
    AZURE_TEST_CHECK(selected.blackout && !selected.glitch && !selected.frameHold);
    AZURE_TEST_CHECK(selected.signal && selected.signal->parameters(3.F) == expected);
    world.tryGet<ScreenSignal>(b)->ratio = .2F;
    AZURE_TEST_CHECK(resolver.resolve(&world, nullptr, 3.F).signal == world.tryGet<ScreenSignal>(b));
    world.removeComponent<ScreenSignal>(b);
    world.tryGet<ScreenSignal>(a)->ratio = 0.F;
    AZURE_TEST_CHECK(!resolver.resolve(&world, nullptr, 4.F).signal);
    AZURE_TEST_CHECK(!resolver.resolve(nullptr, nullptr, 4.F).signal);
}

void checkEffectData() {
    const auto& registry = runtimeComponentRegistry();
    const auto blackout = registry.defaults("azure.screen-blackout").at("data");
    const auto glitch = registry.defaults("azure.screen-glitch").at("data");
    const auto chromatic = registry.defaults("azure.screen-chromatic").at("data");
    AZURE_TEST_CHECK(blackout.at("length") == 0 && blackout.at("speed") == 0 &&
        blackout.at("blindTop") == 0 && blackout.at("blindBottom") == 0 && blackout.at("dotScale") == 1);
    AZURE_TEST_CHECK(glitch.at("length") == 0 && glitch.at("dotScale") == 1 && glitch.at("speed") == 0);
    AZURE_TEST_CHECK(glitch.at("fieldOfView") == 60 && glitch.at("nearPlane") == .1F &&
        glitch.at("farPlane") == 1000 && !glitch.at("cameraActive").get<bool>());
    AZURE_TEST_CHECK(chromatic.at("filamentScale") == 1 && chromatic.at("rage") == 0);
    AZURE_TEST_CHECK(registry.defaults("azure.screen-move").at("data").at("speed") == 0);

    const auto authored = Json::parse(R"json([
        {"type":"azure.screen-blackout","version":1,"data":{"ratio":0.8,"length":0.2,
            "dotScale":15,"speed":5,"blindTop":15.3,"blindBottom":6.3}},
        {"type":"azure.screen-glitch","version":1,"data":{"length":-0.2,"dotScale":18.27,
            "speed":12,"fieldOfView":35,"nearPlane":0.05,"cameraActive":true}},
        {"type":"azure.screen-chromatic","version":1,"data":{"ratio":0.5,"filamentScale":5,"rage":0.075}},
        {"type":"azure.screen-move","version":1,"data":{"ratio":0.5,"speed":0.5}}
    ])json");
    ecs::World world;
    const auto node = world.createEntity();
    for (const auto& envelope : authored) {
        const auto id = envelope.at("type").get<std::string>();
        registry.install(id, world, node, envelope);
        const auto saved = registry.encode(id, world, node);
        registry.remove(id, world, node);
        registry.install(id, world, node, Json::parse(saved.dump()));
    }
    ScreenEffectResolver resolver;
    const auto view = resolver.resolve(&world, nullptr, 0);
    AZURE_TEST_CHECK(view.blackout && view.blackout->blindTop == 15.3F && view.blackout->blindBottom == 6.3F);
    AZURE_TEST_CHECK(view.glitch && view.glitch->dotScale == 18.27F && view.glitch->fieldOfView == 35);
    AZURE_TEST_CHECK(view.move && view.move->speed == .5F && view.chromatic && view.chromatic->rage == .075F);
    registry.remove("azure.screen-blackout", world, node);
    registry.remove("azure.screen-chromatic", world, node);
    registry.remove("azure.screen-move", world, node);
    const auto snapshot = resolver.snapshot(&world, nullptr, 0);
    AZURE_TEST_CHECK(snapshot.glitch && snapshot.glitch->dotScale == 18.27F &&
        snapshot.glitch->nearPlane == .05F && snapshot.glitch->speed == 12);
}

void checkSelection() {
    ecs::World world;
    ScreenEffectResolver resolver;
    const auto first = world.createEntity();
    const auto second = world.createEntity();
    const auto third = world.createEntity();
    game::ScreenBlackout blackout;
    blackout.ratio = .4F;
    world.addComponent(first, blackout);
    blackout.ratio = .8F;
    blackout.ramp = "first max";
    world.addComponent(second, blackout);
    blackout.ramp = "tie";
    world.addComponent(third, blackout);
    world.addComponent(first, game::ScreenChromatic{});
    game::ScreenMove movement;
    movement.ratio = .2F;
    world.addComponent(second, movement);
    game::ScreenGlitch glitch;
    glitch.cameraActive = true;
    world.addComponent(first, glitch);
    world.addComponent(first, game::ScreenFrameHold{false});
    world.addComponent(second, game::ScreenFrameHold{true});
    world.addComponent(first, game::ScreenNoise{.3F, 0.F, "unused"});
    world.addComponent(second, game::ScreenNoise{.6F, .9F, ""});

    const auto effects = resolver.resolve(&world, nullptr, 0);
    AZURE_TEST_CHECK(effects.blackout && effects.blackout->ramp == "first max");
    AZURE_TEST_CHECK(!effects.chromatic && effects.move && effects.move->ratio == .2F);
    AZURE_TEST_CHECK(effects.glitch && effects.glitch->cameraActive && effects.glitch->ratio == 0);
    AZURE_TEST_CHECK(effects.frameHold && effects.noiseOpacity == .6F);

    glitch.ratio = .5F;
    glitch.cameraActive = false;
    world.addComponent(second, glitch);
    const auto stronger = resolver.resolve(&world, nullptr, 0);
    AZURE_TEST_CHECK(stronger.glitch && !stronger.glitch->cameraActive && stronger.glitch->ratio == .5F);
    const auto disabled = resolver.resolve(nullptr, nullptr, 0);
    AZURE_TEST_CHECK(!disabled.blackout && !disabled.chromatic && !disabled.move && !disabled.glitch);
    AZURE_TEST_CHECK(!disabled.frameHold && disabled.noiseOpacity == 0);
}

struct Fixture {
    const fs::path parent = fs::canonical(fs::temp_directory_path());
    const fs::path directory =
        parent /
        ("azure-screen-effects-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { AZURE_TEST_CHECK(fs::create_directory(directory)); }
    ~Fixture() {
        std::error_code error;
        if (fs::weakly_canonical(directory, error).parent_path() == parent && !error)
            fs::remove_all(directory, error);
    }
};

void writeCurve(const fs::path& path, unsigned width, bool whiteFirst) {
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "P6\n" << width << " 1\n255\n";
    for (unsigned i = 0; i < width; ++i)
        out.write(whiteFirst && !i ? "\xff\xff\xff" : "\0\0\0", 3);
    out.close();
}

void checkNoise() {
    Fixture fixture;
    const auto path = fixture.directory / "noise.ppm";
    Project project;
    project.file = fixture.directory / "screen.azureproject";
    project.mounts["assets"] = fixture.directory;
    AssetDatabase assets(project);
    writeCurve(path, 64, true);
    assets.refresh(true);

    ecs::World world;
    const auto node = world.createEntity();
    world.addComponent(node, game::ScreenNoise{.8F, .75F, "assets:/noise.ppm"});
    ScreenEffectResolver resolver;
    bool rejected = false;
    try {
        (void)resolver.resolve(&world, nullptr, 0);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    game::ScreenChromatic effect;
    effect.ratio = .3F;
    effect.noise = effect.timeline = "assets:/noise.ppm";
    world.addComponent(node, effect);
    const auto frozen = resolver.snapshot(&world, &assets, 0);
    AZURE_TEST_CHECK(frozen.chromatic && frozen.chromatic->noise == assets.resolveReference(effect.noise));
    world.tryGet<game::ScreenChromatic>(node)->ratio = 0;
    AZURE_TEST_CHECK(!resolver.snapshot(&world, &assets, 0).chromatic && frozen.chromatic->ratio == .3F);
    auto sample = [&](float seconds) { return resolver.resolve(&world, &assets, seconds).noiseOpacity; };
    rejected = false;
    try {
        (void)sample(std::numeric_limits<float>::infinity());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    // A ten-second loop samples a half-texel blend at the wrap boundary.
    AZURE_TEST_CHECK(std::abs(sample(0) - .5F) < 1e-5F);
    AZURE_TEST_CHECK(std::abs(sample(10) - .5F) < 1e-5F);
    AZURE_TEST_CHECK(std::abs(sample(5.F / 64) - .2F) < 1e-5F);
    AZURE_TEST_CHECK(std::abs(sample(-5.F / 64) - .8F) < 1e-5F);
    world.addComponent(world.createEntity(), game::ScreenNoise{.4F, 0, ""});
    AZURE_TEST_CHECK(sample(5.F / 64) == .4F);

    writeCurve(path, 64, false);
    assets.refresh(true);
    AZURE_TEST_CHECK(sample(5.F / 64) == .8F);
    writeCurve(path, 32, true);
    assets.refresh(true);
    rejected = false;
    try {
        (void)sample(0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    writeCurve(path, 64, true);
    assets.refresh(true);
    AZURE_TEST_CHECK(sample(5.F / 64) == .4F);
}

} // namespace

int main() try {
    checkEmissionPublication();
    checkSceneBlur();
    checkSignal();
    checkEffectData();
    checkSelection();
    checkNoise();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

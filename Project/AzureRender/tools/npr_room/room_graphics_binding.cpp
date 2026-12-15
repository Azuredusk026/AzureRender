// Real script bindings and RmlUi input. No presentation device or user profile.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "app/ProjectRuntimeAssembly.hpp"
#ifdef ROOM_TEST_SAMPLING
#include "app/SceneSamplingSettings.hpp"
#endif
#include "foundation/NativeFilePath.hpp"
#include "runtime/ComponentCodec.hpp"
#include "runtime/GameComponents.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include "runtime/ScriptRuntime.hpp"
#include <RmlUi/Core.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace azurerender;
using Json = nlohmann::json;
using Rect = std::array<float, 4>;

struct Renderer final : Rml::RenderInterface {
    std::uintptr_t next = 0;
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override { return ++next; }
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String&) override { size = {16, 16}; return ++next; }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return ++next; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};

void require(bool valid, const std::string& message) {
    if (!valid) throw std::runtime_error(message);
}

Rect bounds(Rml::Element& el) {
    const auto p = el.GetAbsoluteOffset(Rml::BoxArea::Border);
    const auto s = el.GetBox().GetSize(Rml::BoxArea::Border);
    return {p.x, p.y, s.x, s.y};
}

Rml::Element& part(Rml::Element& el, const std::string& tag) {
    for (int i = 0; i < el.GetNumChildren(true); ++i)
        if (el.GetChild(i)->GetTagName() == tag) return *el.GetChild(i);
    throw std::runtime_error("Missing native slider part " + tag);
}

int midpoint(float x, float width) { return static_cast<int>(std::lround(x + width * .5f)); }

constexpr auto samplingType = "azure.scene-sampling";

void installWindow(RuntimeLifecycle& runtime, ecs::Entity actor, Json& log) {
    auto& registry = runtimeComponentRegistry();
    registry.seal();
    Json components;
    std::ifstream("window.json") >> components;
    const auto defaults = registry.defaults(samplingType);
    require(defaults == components.at(samplingType) && defaults.at("version") == 1 &&
            defaults.at("data").at("scalePercent") == 100, "Sampling defaults mismatch");
    for (int percent = 35; percent <= 100; ++percent)
        registry.validateWrite(samplingType, "scalePercent", percent, false);
    for (const auto& invalid : Json::array({34, 101, 50.5, "75", true})) {
        bool rejected = false;
        try {
            registry.validateWrite(samplingType, "scalePercent", invalid, false);
        } catch (const std::invalid_argument&) {
            rejected = !invalid.is_number_integer();
        } catch (const std::out_of_range&) {
            rejected = invalid.is_number_integer();
        }
        require(rejected, "Invalid sampling value accepted");
    }
    installComponents(runtime.world(), actor, components);
    log["component"] = registry.describe(samplingType);
    log["initial"] = registry.encode(samplingType, runtime.world(), actor);
    require(log["initial"] == defaults, "Component installation failed");
}

void exercise(const std::string& mode, const fs::path& font, const std::string& token, Json& log) {
    constexpr auto slot = "room-graphics-options";
    const bool sampling = !token.empty();
    const auto tag = sampling ? "-room-c46-sampling-" : "-room-c45-binding-";
    const auto cwd = fs::current_path();
    const auto runs = fs::path(__FILE__).parent_path().parent_path().parent_path() / "build/runs";
    const auto leaf = cwd.filename().string();
    const bool invalidSave = sampling && mode == "invalid";
    const auto profile = cwd / (invalidSave ? "invalid-profile" : "test-profile");
    const auto profileId = sampling ? token : (leaf.substr(0, 5) == "bind-" ? leaf.substr(5) : "");
    require(runs.is_absolute() && cwd.parent_path().parent_path() == runs &&
            cwd.parent_path().filename().string().find(tag) != std::string::npos &&
            fs::is_regular_file(cwd.parent_path() / "budget.json") &&
            profileId.size() == 32 && profileId.find_first_not_of("0123456789abcdef") == std::string::npos &&
            leaf == (sampling ? "s" + profileId.substr(0, 5) : "bind-" + profileId) &&
            fs::is_directory(profile) && fs::canonical(profile) == profile, "Invalid test root");
    Project project;
    project.id = (sampling ? "c46-" : "c45-") + profileId + (invalidSave ? "-invalid" : "");
    project.file = cwd / "test.azureproject";
    project.mounts.emplace("assets", cwd / "assets");
    std::ifstream(cwd / "input.json") >> project.runtimeConfiguration;
    auto store = std::make_shared<ProjectSaveStore>(profile, project.id);
    const auto directory = store->contentDirectory("probe").parent_path();
    const auto target = directory / "save-room-graphics-options.json";
    require(directory.parent_path() == nativeFilePath(profile) &&
            nativeFilePath(fs::weakly_canonical(directory)) == directory, "Redirected profile");
    if (mode == "create" || invalidSave) {
        require(fs::is_empty(profile), "Already used test profile");
        if (invalidSave) store->write(slot, Json::array({1, 1, 34}));
    } else {
        require(fs::is_regular_file(target) && nativeFilePath(fs::canonical(target)) == target &&
                fs::hard_link_count(target) == 1, "Missing or redirected snapshot");
    }
    log = {{"pid", GetCurrentProcessId()}, {"mode", mode}, {"project", project.id},
           {"before", store->read(slot)}, {"writes", Json::array()}, {"drags", Json::array()}};
    AssetDatabase assets(project);
    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "room-display-window";
    runtime.loadScene(scene);
    runtime.start();
    const auto actor = runtime.entity("room-display-window");
#ifdef ROOM_TEST_SAMPLING
    require(sampling, "Missing sampling project ID");
    SettingRegistry settings;
    registerEngineSettings(settings);
    settings.start();
    RenderSettings authored;
    authored.scalePercent = 63;
    const auto resolved = [&] {
        return resolveSceneSamplingSettings(&settings, authored, &runtime.world()).scalePercent;
    };
    require(resolved() == 63, "Missing authored fallback");
#else
    require(!sampling, "Sampling requires matching host objects");
#endif
    if (sampling) {
        installWindow(runtime, actor, log);
    } else {
        game::WindowPresentation state;
        state.locale = 3;
        runtime.world().addComponent(actor, state);
    }
    runtime.world().addComponent(actor, game::Script{"assets:/display.lua", true});
    GameRuntime simulation(runtime, application::systems(), application::configuration(project));
    Renderer renderer;
    GameUi ui("preview.rml", font, renderer);
    ui.resize(1280, 720, 1.f);
    std::string request;
    ui.setActionHandler([&](std::string action) {
        require(simulation.input().activate(action), "Unregistered action: " + action);
        log["actions"].push_back(action);
    });
    auto scripts = application::scripts(project, runtime, simulation, assets);
    scripts->setSaveStore(store);
    scripts->setUiProvider([&] { return &ui; });
    scripts->setUiHandler([&](std::string id, std::string text) {
        if (id == "probe-request") request = text;
        else if (id == "probe-result") log["writes"].push_back(text);
        else ui.setText(id, text);
    });
    simulation.setBeforeStep([&](double dt) { scripts->fixedStep(dt); });
    const auto tick = [&] {
        const auto elapsed = simulation.advance(1. / 60.);
        ui.update(elapsed);
        if (!scripts->errors().empty()) throw std::runtime_error(scripts->errors().front());
        require(elapsed > 0 && scripts->activeCount() == 1, "Inactive display script");
        if (sampling) {
            const auto component = runtimeComponentRegistry().encode(samplingType, runtime.world(), actor);
            const auto value = component.at("data").at("scalePercent").get<int>();
            const auto saved = store->read(slot);
            require(value == (saved.is_null() || invalidSave ? 100 : saved.at(2).get<int>()),
                    "ECS and saved scale diverged");
            log["scaleByStep"].push_back(value);
#ifdef ROOM_TEST_SAMPLING
            const auto actual = resolved();
            require(actual == static_cast<unsigned>(value), "Host resolver and ECS diverged");
            log["resolvedByStep"].push_back(actual);
#endif
        }
    };
    const auto settle = [&] { for (int i = 0; i < 10; ++i) tick(); };
    const auto click = [&](const std::string& id, const std::string& action) {
        const auto b = ui.bounds(id);
        const int x = midpoint(b[0], b[2]), y = midpoint(b[1], b[3]);
        require(ui.wantsPointer(x, y), "No hit: " + id);
        ui.pointer(x, y, true);
        tick();
        ui.pointer(x, y, false);
        require(simulation.input().pressed(action), "Missing action: " + action);
        tick();
    };
    const auto check = [&](const std::string& expected) {
        log["requests"].push_back(request);
        require(request == expected, "Unexpected request " + request + " expected " + expected);
        require(runtime.world().tryGet<game::WindowPresentation>(actor)->vsync == (expected.back() == '1'),
                "ECS vsync mismatch");
    };
    settle();
    click("display-toggle", "display-toggle");
    settle();
    click("settings-tab-graphics", "settings-tab-graphics");
    settle();
    auto& context = *Rml::GetContext(0);
    auto& doc = *context.GetDocument(0);
    auto* range = doc.GetElementById("settings-scale-percent");
    require(range && range->IsVisible(true), "Hidden slider");
    auto& bar = part(*range, "sliderbar");
    auto& track = part(*range, "slidertrack");
    const auto choose = [&](const std::string& name) {
        const auto id = "settings-quality-" + name;
        click(id, id);
        require(doc.GetElementById(id)->IsClassSet("selected"), "Missing selection: " + id);
    };
    const auto drag = [&](int percent, bool reject = false) {
        const auto previous = store->read(slot);
        const auto issued = log["writes"].size();
        const auto prior = request;
        const auto b = bounds(bar), t = bounds(track);
        const int x = midpoint(b[0], b[2]), y = midpoint(b[1], b[3]);
        const int to = midpoint(t[0] + (percent - 35) / 65.f * (t[2] - b[2]), b[2]);
        require(context.GetElementAtPoint({float(x), float(y)}) == &bar, "Missed slider thumb");
        ui.pointer(x, y, true);
        tick();
        Json steps = Json::array();
        for (int i = 1; i <= 10; ++i) {
            ui.pointer(x + (to - x) * i / 10, y, true);
            tick();
            const int value = static_cast<int>(std::stof(ui.formValue("settings-scale-percent")));
            steps.push_back(value);
            require(ui.text("settings-scale-value") == std::to_string(value) + "%", "Preview lagged");
            require(request == prior && store->read(slot) == previous && log["writes"].size() == issued,
                    "Premature drag submission");
        }
        require(steps.back() == percent, "Target missed");
        ui.pointer(to, y, false);
        require(simulation.input().pressed("settings-scale-commit"), "Missing range commit");
        tick();
        const auto after = store->read(slot);
        log["drags"].push_back({{"steps", steps}, {"previous", previous}, {"after", after}, {"request", request}});
        require(log["writes"].size() == issued + 1 && log["writes"].back() == (reject ? "false" : "true"),
                "Unexpected persistence result");
        require(reject ? after == previous : after == Json::array({1, previous.at(1), percent}),
                "Unexpected disk value");
        require(ui.text("settings-scale-value") == std::to_string(after.at(2).get<int>()) + "%", "Stale label");
    };
    if (invalidSave) {
        check("high/100/0");
        require(store->read(slot) == log["before"] && log["writes"].empty(), "Bad save was mutated");
    } else if (mode == "create") {
        check("high/100/0");
        click("settings-vsync-on", "settings-vsync-on");
        for (const std::string name : {"low", "medium", "high"}) {
            choose(name);
            check(name + "/100/1");
        }
        for (const int value : {35, 50, 75, 100}) {
            drag(value);
            check("high/" + std::to_string(value) + "/1");
        }
        choose("medium");
        drag(75);
        check("medium/75/1");
    } else if (mode == "reject") {
        check("medium/75/1");
        std::unique_ptr<void, decltype(&CloseHandle)> lock(
            CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr), CloseHandle);
        require(lock.get() != INVALID_HANDLE_VALUE, "Test file lock failed");
        drag(35, true);
        check("medium/75/1");
        require(ui.text("display-status") == "Could not save display settings.", "No rejection notice");
    } else if (mode == "recover") {
        check("medium/75/1");
        drag(50);
        check("medium/50/1");
    } else {
        const auto expected = mode == "final" ? "medium/50/1" : "medium/75/1";
        check(expected);
        choose("medium");
        click("settings-tab-general", "settings-tab-general");
        settle();
        click("settings-tab-graphics", "settings-tab-graphics");
        settle();
        check(expected);
    }
    click("settings-close", "display-toggle");
    settle();
    scripts->shutdown();
    require(scripts->errors().empty() && scripts->diagnostics().empty(), "Script diagnostics");
    log["diagnostics"] = 0;
    log["after"] = store->read(slot);
    log["vsync"] = store->read("room-vsync");
#ifdef ROOM_TEST_SAMPLING
    const auto restored = resolved();
    constexpr auto key = "render.scalePercent";
    for (const auto explicitValue : {100U, 42U}) {
        require(settings.set(key, explicitValue, SettingSource::CommandLine).passed, "Override rejected");
        settings.applyPending();
        const auto applied = resolved();
        require(applied == explicitValue, "Explicit layer lost priority");
        log["explicit"].push_back(applied);
    }
    require(settings.reset(key, SettingSource::CommandLine).passed, "Override reset failed");
    settings.applyPending();
    require(resolved() == restored, "Override reset lost request");
    runtimeComponentRegistry().remove(samplingType, runtime.world(), actor);
    log["removed"] = resolved();
    require(log["removed"] == 63, "Removed request remained active");
    runtimeComponentRegistry().install(samplingType, runtime.world(), actor, log.at("initial"));
    log["reinstalled"] = resolved();
    require(log["reinstalled"] == 100, "Reinstalled request inherited state");
#endif
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) return 2;
    Json log;
    try {
        exercise(argv[1], fs::u8path(argv[2]), argc == 4 ? argv[3] : "", log);
        std::cout << log.dump() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n' << log.dump() << '\n';
        return 1;
    }
}

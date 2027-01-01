#include "runtime/ComponentRegistry.hpp"
#include "runtime/ComponentCodec.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace azurerender;
namespace {
struct ToolLabel { std::string text = "untitled"; float weight = 1; unsigned transientCount = 0; };
struct Counter { std::uint32_t value = 0; };
void require(bool value, const char* reason) { if (!value) throw std::runtime_error(reason); }
template<class F> void rejects(F&& action) {
    bool rejected = false;
    try { action(); } catch (const std::exception&) { rejected = true; }
    require(rejected, "Invalid component accepted");
}
}
int main() {
    try {
        auto registry = makeRuntimeComponentRegistry();
        registry.registerComponent<ToolLabel>(reflection::reflectedType<ToolLabel>("tool.label", 1, {
            reflection::property<ToolLabel>("text", "Text", &ToolLabel::text, 0, 0),
            reflection::property<ToolLabel>("weight", "Weight", &ToolLabel::weight, 0, 100)}));
        auto counter = reflection::reflectedType<Counter>("tool.counter", 2, {
            reflection::property<Counter>("value", "Value", &Counter::value, 0, 100)});
        counter.properties[0].category = "Statistics";
        counter.properties[0].tooltip = "Read-only sample count";
        counter.properties[0].readOnly = true;
        counter.properties[0].toolVisible = false;
        registry.registerComponent<Counter>(std::move(counter));
        registry.addMigration("tool.counter", 1, [](auto data) { data["value"] = data.at("count"); data.erase("count"); return data; });
        ecs::World world;
        auto entity = world.createEntity();
        for (const auto* type : {"azure.atmosphere", "azure.ocean-surface", "azure.volumetric-cloud",
                                 "azure.shoreline", "azure.shore-obstacle", "azure.water-medium",
                                 "azure.granular-surface"}) {
            const auto defaults = registry.defaults(type);
            registry.install(type, world, entity, defaults);
            require(registry.encode(type, world, entity) == defaults, "Environment component round trip failed");
            require(defaults.at("version") == 1, "Wrong environment component version");
            registry.remove(type, world, entity);
        }
        rejects([&] { registry.validateWrite("azure.volumetric-cloud", "coverage", 1.1); });
        rejects([&] { registry.validateWrite("azure.ocean-surface", "cascadeCount", 2); });
        constexpr auto surface = "azure.granular-surface";
        rejects([&] { registry.validateWrite(surface, "recoverySeconds", 0); });
        rejects([&] { registry.validateWrite(surface, "smoothing", .251); });
        rejects([&] { registry.validateWrite(surface, "lightColor", {1., 2.}); });
        rejects([&] { registry.validateWrite(surface, "depth", .25); });
        require(registry.defaults(surface)["data"]["driftDensity"] == 0, "Ambient transport must be opt-in");
        rejects([&] { registry.validateWrite(surface, "driftDensity", 2.1); });
        rejects([&] { registry.validateWrite(surface, "windDirectionDegrees", 181); });
        rejects([&] { registry.validateWrite(surface, "windSpeedMetersPerSecond", -.1); });
        rejects([&] {
            auto doc = registry.defaults(surface);
            doc["version"] = 2;
            registry.install(surface, world, entity, doc);
        });
        rejects([&] {
            auto doc = registry.defaults(surface);
            doc["data"]["heightResource"] = std::string(257, 'a');
            registry.install(surface, world, entity, doc);
        });
        constexpr auto water = "azure.water-medium";
        rejects([&] { registry.validateWrite(water, "absorptionPerMeter", {-.1,0.,.2}); });
        rejects([&] { registry.validateWrite(water, "scatteringPerMeter", {1.,0.}); });
        rejects([&] { registry.validateWrite(water, "volumeRadii", {1.,0.,3.}); });
        rejects([&] { registry.validateWrite(water, "refractiveIndex", .99); });
        require(registry.defaults(water).at("data").at("windowSlopeScale") == 1.,
                "Existing underwater views must keep the full wave slope");
        registry.validateWrite(water, "windowSlopeScale", 0.);
        rejects([&] { registry.validateWrite(water, "windowSlopeScale", -.01); });
        rejects([&] { registry.validateWrite(water, "windowSlopeScale", 1.01); });
        rejects([&] { registry.validateWrite(water, "lightSteps", 0); });
        rejects([&] { registry.validateWrite(water, "spotAnisotropy", 1.); });
        rejects([&] { registry.validateWrite(water, "sunScatter", -.01); });
        rejects([&] { registry.validateWrite(water, "causticDepthMeters", 0.); });
        rejects([&] { registry.validateWrite(water, "causticStrength", 3.01); });
        rejects([&] { registry.validateWrite(water, "snowDensity", -1.); });
        rejects([&] { registry.validateWrite(water, "driftMetersPerSecond", {0.,0.,6.}); });
        rejects([&] { registry.validateWrite(water, "wideGlow", 1.1); });
        rejects([&] { registry.validateWrite(water, "focusDistanceMeters", 0.); });
        rejects([&] { registry.validateWrite(water, "defocusPixels", 7); });
        rejects([&] { registry.validateWrite(water, "diagnostic", 8); });
        registry.validateWrite(water, "diagnostic", 7);
        auto futureWater = registry.defaults(water);
        futureWater["version"] = 2;
        rejects([&] { registry.install(water, world, entity, futureWater); });
        require(!registry.contains(water,world,entity), "Unsupported water version was installed");
        constexpr auto obstacleType = "azure.shore-obstacle";
        auto obstacle = registry.defaults(obstacleType);
        require(obstacle["data"]["enabled"] == true, "Marked static geometry must obstruct water");
        obstacle["data"]["enabled"] = false;
        registry.install(obstacleType, world, entity, obstacle);
        require(registry.encode(obstacleType, world, entity) == obstacle, "Disabled shore obstacle changed");
        registry.remove(obstacleType, world, entity);
        rejects([&] { registry.validateWrite(obstacleType, "enabled", "yes"); });
        auto invalidSun = registry.defaults("azure.atmosphere");
        invalidSun["data"]["sunDirection"] = {0,0,0};
        rejects([&] { registry.install("azure.atmosphere", world, entity, invalidSun); });
        require(!registry.contains("azure.atmosphere", world, entity), "Invalid component was installed");
        constexpr auto noiseType = "azure.screen-noise";
        auto noise = registry.defaults(noiseType);
        require(noise["data"]["opacity"] == 0, "Screen noise must be inactive by default");
        noise["data"]["opacity"] = .375;
        registry.install(noiseType, world, entity, noise);
        require(registry.contains(noiseType, world, entity), "Screen noise data was not installed");
        require(registry.encode(noiseType, world, entity) == noise, "Screen noise data did not roundtrip");
        rejects([&] { registry.validateWrite(noiseType, "opacity", 1.1); });
        auto label = registry.defaults("tool.label"); label["data"]["text"] = "asset inspector";
        registry.install("tool.label", world, entity, label);
        require(world.tryGet<ToolLabel>(entity)->text == "asset inspector", "External component was not installed");
        require(registry.encode("tool.label", world, entity) == label, "External component roundtrip failed");
        world.tryGet<ToolLabel>(entity)->transientCount = 23;
        registry.install("tool.label", world, entity, label);
        require(world.tryGet<ToolLabel>(entity)->transientCount == 23, "Reflected update reset runtime-only component state");
        world.tryGet<ToolLabel>(entity)->weight = 17;
        auto partial = label; partial["data"].erase("weight");
        registry.install("tool.label", world, entity, partial);
        require(world.tryGet<ToolLabel>(entity)->weight == 17, "Partial update reset an omitted property");
        registry.install("tool.label", world, entity, label);
        registry.install("tool.counter", world, entity, {{"type", "tool.counter"}, {"version", 1}, {"data", {{"count", 7}}}});
        require(world.tryGet<Counter>(entity)->value == 7, "External migration failed");
        auto description = registry.describe("tool.counter");
        constexpr struct { const char* type; const char* label; const char* category; } builtins[] = {
            {"azure.transform", "Transform", "General"},
            {"azure.renderable", "Mesh Renderer", "Rendering"},
            {"azure.camera", "Camera", "Rendering"},
            {"azure.camera-output", "Camera Output", "Rendering"},
            {"azure.post-process", "Post-Process Volume", "Rendering"},
            {"azure.planar-reflector", "Planar Reflection", "Rendering"},
            {"azure.atmosphere", "Atmosphere", "Rendering"},
            {"azure.ocean-surface", "Ocean", "Rendering"},
            {"azure.volumetric-cloud", "Volumetric Clouds", "Rendering"},
            {"azure.light-control", "Light Control", "Rendering"},
            {"azure.rigid-body", "Rigidbody", "Physics"},
            {"azure.character", "Character Controller", "Physics"},
            {"azure.hinge", "Hinge Joint", "Physics"},
            {"azure.animator", "Animator", "Animation"},
            {"azure.audio-source", "Audio Source", "Audio"},
            {"azure.audio-mix", "Audio Mixer Routing", "Audio"},
            {"azure.game-ui", "UI Document", "UI"},
            {"azure.particle-emitter", "Particle System", "Effects"},
            {"azure.script", "Script (Lua / C#)", "Scripts"},
            {"azure.interactable", "Interactable", "Gameplay"},
        };
        for (const auto& component : builtins) {
            const auto info = registry.describe(component.type);
            if (info.at("label") != component.label || info.at("category") != component.category)
                throw std::runtime_error(std::string("Unexpected component presentation: ") + component.type);
            const auto envelope = registry.defaults(component.type);
            require(envelope.at("type") == component.type && envelope.at("version") == info.at("version"),
                    "Display labels must not replace component identities");
        }
        for (const auto& [type, metadata] : registry.metadata().types())
            if (type.rfind("azure.screen-", 0) == 0)
                require(registry.describe(type).at("category") == "Effects/Screen Effects",
                        "Screen effects must be offered in the nested effects category");
        require(!registry.describe("azure.renderable").at("removable").get<bool>() &&
                !registry.describe("azure.transform").at("removable").get<bool>(),
                "Implicit scene components cannot be removed or added twice");
        require(registry.describe("azure.camera-output").at("requires") == Json::array({"azure.camera"}),
                "The Camera Output dependency must survive presentation changes");
        require(registry.describe("azure.rigid-body").value("conflicts",Json::array())==Json::array({"azure.character"}),"Component conflicts must be discoverable");
        require(registry.describe("azure.audio-source").value("enabledField",std::string())=="enabled","Only supported behavior state is exposed");
        require(registry.describe("tool.counter").value("label",std::string())=="tool.counter","External registrations have a usable fallback label");
        registry.validateComposition({{"tool.label", label}});
        rejects([&] { registry.validateComposition({{"unknown", label}}); });
        rejects([&] {
            registry.validateComposition({{"azure.rigid-body", registry.defaults("azure.rigid-body")},
                                          {"azure.character", registry.defaults("azure.character")}});
        });
        require(description.at("properties")[0].at("readOnly") == true, "Read-only metadata missing");
        require(description.at("properties")[0].at("toolVisible") == false, "Visibility metadata missing");
        rejects([&] { registry.validateWrite("tool.counter", "value", 8); });
        rejects([&] { registry.install("unknown", world, entity, label); });
        auto bad = label; bad["data"]["typo"] = 1;
        rejects([&] { registry.install("tool.label", world, entity, bad); });
        bad = label; bad["data"]["weight"] = std::numeric_limits<double>::infinity();
        rejects([&] { registry.install("tool.label", world, entity, bad); });
        require(world.tryGet<ToolLabel>(entity)->weight == 1, "Failed install mutated existing component");
        // Field validation must not apply cross-field rules against unrelated defaults.
        auto camera=registry.defaults("azure.third-person-camera");
        require(camera.at("data").at("target") == "", "A follow camera must not assume a project node id");
        camera["data"]["distance"]=12;
        camera["data"]["maximumDistance"]=16;
        registry.install("azure.third-person-camera",world,entity,camera);
        registry.validateWrite("azure.third-person-camera","minimumDistance",8);
        camera["data"]["minimumDistance"]=8;
        registry.install("azure.third-person-camera",world,entity,camera);
        require(registry.encode("azure.third-person-camera",world,entity).at("data").at("minimumDistance")==8, "Valid camera edit rejected");
        registry.remove("tool.label", world, entity);
        require(!registry.contains("tool.label", world, entity), "Remove did not remove component");
        rejects([&] { registry.encode("tool.label", world, entity); });
        rejects([&] { registry.install("tool.label", world, 0, label); });
        runtimeComponentRegistry().registerComponent<ToolLabel>(reflection::reflectedType<ToolLabel>("tool.label", 1, {
            reflection::property<ToolLabel>("text", "Text", &ToolLabel::text, 0, 0),
            reflection::property<ToolLabel>("weight", "Weight", &ToolLabel::weight, 0, 100)}));
        validateComponents({{"tool.label", label}});
        installComponents(world, entity, {{"tool.label", label}});
        require(world.tryGet<ToolLabel>(entity)->text == "asset inspector", "Production codec bypassed registration");
        registry.seal();
        rejects([&] { registry.registerComponent<Counter>(reflection::reflectedType<Counter>("tool.late",1,{
            reflection::property<Counter>("value","Value",&Counter::value,0,100)})); });
        std::cout << "Registered components, metadata, migration and production codec passed\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}

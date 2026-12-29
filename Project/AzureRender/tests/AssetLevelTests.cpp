#include "runtime/AssetDatabase.hpp"
#include "assets/AssetDecodeBatch.hpp"
#include "render/OctahedralEnvironment.hpp"
#include "render/FogVolumeData.hpp"
#include "render/sky/SkyLayerUniform.hpp"
#include "render/RenderQuality.hpp"
#include "runtime/EngineSettings.hpp"
#include "scene/SceneDescription.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/ResidentEnvironment.hpp"
#include "scene/SkyLayer.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/LightingVariants.hpp"
#include "runtime/MaterialDocument.hpp"
#include "granular/SurfaceResourceChecks.hpp"
#include "render/SkyMaterialCases.hpp"
#include <fstream>
#include <iterator>
#include <future>
#include <vector>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <chrono>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
using namespace azurerender;
void checkAt(bool value,int line) { if (!value) throw std::runtime_error("Asset/level contract failed at line "+std::to_string(line)); }
#define check(value) checkAt((value),__LINE__)
void write(const std::filesystem::path& p,const std::string& data) { std::ofstream(p) << data; }
static void testLightingScenario(const AssetDatabase& db, const std::filesystem::path& folder) {
    auto source = nlohmann::json::parse(R"({
        "schemaVersion":1,"id":"gallery","sceneType":"character","resources":[],
        "nodes":[{"id":"stand"}],
        "lights":[{"id":"bulb","nodeId":"stand","intensity":0,"enabled":false},
                  {"id":"sun","nodeId":"stand","shape":{"type":"directional"}}],
        "lightingScenario":{"schemaVersion":1,"preset":"night",
            "sky":{"color":[0.04,0.11,0.24],"intensity":0.6,"cloudCoverage":0.15},
            "mainLight":{"direction":[-4,-3,0],"intensity":0.25,"colorTemperature":9000,"replaceDirectional":true},
            "interiorLights":[{"id":"bulb","color":[1,0.4,0.2],"colorTemperature":3500,"intensity":1.2,
                                "radius":0.8,"falloff":"inverse-square","specularScale":0.3}],
            "renderSettings":{"exposure":-0.8,"bloomStrength":0.42,"vignetteStrength":0.2}}
    })");
    auto level = Level::parse(source, db);
    const auto& settings = level.scene.renderSettings;
    check(settings.sceneLightingEnabled && settings.sky.mode == SkyMode::Procedural);
    check(settings.sky.color[2] == .24F && settings.sky.intensity == .6F);
    check(settings.grade.exposureEv == -.8F && settings.grade.vignetteStrength == .2F && settings.bloom.strength == .42F);
    check(level.scene.lights.size() == 3 && level.scene.lights[0].enabled && !level.scene.lights[1].enabled);
    check(level.scene.lights[0].color[1] == .4F && level.scene.lights[0].intensity == 1.2F);
    check(level.scene.lights[0].radius == .8F && level.scene.lights[0].shape.specularScale == .3F);
    check(level.scene.lights[0].shape.falloff == LightFalloff::InverseSquare);
    const auto& main = level.scene.lights.back();
    check(main.shape.direction[0] == -.8F && main.shape.direction[1] == -.6F && main.color[2] > main.color[0]);
    const auto& fields = level.scene.nodes.back().renderComponents;
    check(fields && fields->get<scene::SkyLayer>() && fields->get<scene::SkyLayer>()->starIntensity == 1.F);
    check(fields->get<scene::SkyLayer>()->cloudCoverage == .15F);
    const auto path = folder / "gallery.azurelevel";
    level.save(path);
    const auto reopened = Level::load(path, db);
    check(reopened.scene.nodes.size() == 2 && reopened.scene.lights.size() == 3);
    check(reopened.resourceKey == level.resourceKey && reopened.reloadKey() == level.reloadKey());
    std::filesystem::remove(path);
    auto other = source;
    other["lightingScenario"]["sky"]["cloudCoverage"] = .82;
    other["lightingScenario"]["interiorLights"][0]["enabled"] = false;
    auto next = Level::parse(other, db);
    check(next.resourceKey != level.resourceKey && !next.scene.lights[0].enabled);
    for (const auto& invalid : {"schemaVersion", "direction", "cloudCoverage", "starIntensity", "replaceNodes",
                               "interiorLights", "renderSettings"}) {
        auto broken = source;
        auto& scenario = broken["lightingScenario"];
        const std::string key = invalid;
        if (key == "direction") scenario["mainLight"][key] = {0,0,0};
        else if (key == "schemaVersion") scenario[key] = 99;
        else if (key == "interiorLights") scenario[key].push_back(scenario[key][0]);
        else if (key == "renderSettings") scenario[key]["vignetteStrength"] = 2;
        else if (key == "replaceNodes") scenario["sky"][key] = {"absent"};
        else scenario["sky"][key] = -1;
        bool rejected = false;
        try { (void)Level::parse(broken, db); } catch (const std::exception&) { rejected = true; }
        check(rejected);
    }
}
static void testIndependentViews(const AssetDatabase& db, const std::filesystem::path& root, nlohmann::json data) {
    using Json = nlohmann::json;
    for (int tier : {-1,0,1,2}) {
        SettingRegistry registry;
        registerEngineSettings(registry);
        check(registry.set(kRenderQualityTier, tier, SettingSource::Project).passed);
        registry.start();
        check(skyDetailTier(registry) == (tier < 0 ? 2U : static_cast<unsigned>(tier)));
        check(renderQualityReport(registry,1,1,0,"").at("skyDetailTier") == skyDetailTier(registry));
    }
    const auto copyNode = [&](int source, const std::string& id) {
        auto copy = data.at("nodes")[source];
        copy["id"] = id;
        data["nodes"].push_back(std::move(copy));
    };
    copyNode(0, "window");
    copyNode(1, "foreground");
    copyNode(1, "landmark");
    data["nodes"][3]["components"][ecs::LightingSelector::kTypeId]["data"]["index"] = 1;
    auto& views = data["lightingVariants"]["skyViews"];
    views["selector"] = "window";
    auto& options = views["entries"] = Json::array();
    for (int i = 0; i < 29; ++i) {
        auto& view = options.emplace_back(Json::object());
        view["name"] = "view-" + std::to_string(i);
        view["activeNodes"] = Json::array();
        if (i % 2) view["activeNodes"].push_back("foreground");
        if (i == 28) view["activeNodes"].push_back("landmark");
        view["sky"] = i ? Json{{"seed",i},{"particleKind",1+(i-1)%6},{"particleSpeed",.5},
            {"gradientMix",.8},{"zenithColor",{.1,.4,.6}},{"horizonColor",{.5,.6,.7}},
            {"cloudDepth",.7},{"cloudSoftness",3.5},{"aurora",.6},{"cityLights",.2},{"backgroundScale",1.7},
            {"cloudLighting",1},{"cloudColor",{.7,.4,.2}},{"cloudHighlightColor",{11.3,3.4,1.1}},
            {"highAltitudeCloudColor",{1.7,1.5,1.3}},{"hazeColor",{.6,.5,.4}},
            {"cloudLightDirection",{-.8,-.6,0}},{"cloudSunHighlightFalloff",19.1},
            {"cloudBankHeight",.55},{"cloudBankVariation",.95},{"cloudBankOpacity",.7},
            {"starDensity",2.5},{"starClustering",.85},{"particleTint",{.3,.6,.9}}} : Json::object();
    }
    const auto path = root / "window-views.azurelevel";
    Level::parse(data,db).save(path);
    const auto level = Level::load(path,db);
    const auto& table = *level.lightingVariants;
    check(table.entries.size() == 2 && table.skyViews.size() == 29);
    check(level.scene.nodes.back().renderComponents == table.skyViews[1].skies[0]);
    check(level.scene.nodes.back().renderComponents->get<scene::SkyLayer>()->particleKind == 1);
    check(level.scene.nodes[4].visible && !level.scene.nodes[5].visible);
    RuntimeLifecycle runtime;
    runtime.loadScene(level.scene);
    const auto install = [&](const char* node) {
        const auto entity = runtime.entity(node);
        installComponents(runtime.world(),entity,level.components.at(node));
        return runtime.world().tryGet<ecs::LightingSelector>(entity);
    };
    install("control");
    auto* window = install("window");
    auto* time = runtime.world().tryGet<ecs::LightingSelector>(runtime.entity("control"));
    const auto revision = runtime.sceneRevision();
    auto frame = runtime.snapshotScene();
    for (int i=0; i<29; ++i) for (int t : {0,1}) {
        time->index = t;
        window->index = i;
        const LightingVariants::SkyView* selected = nullptr;
        const auto& lights = table.apply(frame,runtime,&selected);
        check(selected == &table.skyViews[i] && &lights == &table.entries[t]);
        check(frame.nodes[4].visible == (i % 2 != 0) && frame.nodes[5].visible == (i == 28));
        check(frame.nodes[1].visible == (t == 0) && frame.lights.front().enabled == (t == 1));
        const auto& components = frame.nodes.back().renderComponents;
        check(components == selected->skies[t]);
        const auto* basis = components->get<scene::ResidentEnvironment>();
        check(basis && basis->color == scene::ResidentEnvironment{}.color);
        check(!components->envelopes.contains(scene::ResidentEnvironment::kTypeId));
        if (!i) check(components == lights.sky);
        const auto* layer = components->get<scene::SkyLayer>();
        check(layer->seed == i && layer->starIntensity == (t ? .8F : 0.F));
        scene::SceneDescription snapshot;
        snapshot.nodes.emplace_back().renderComponents = components;
        std::array<float,4> right{},up{},color{};
        SkyDetailUniform detail;
        writeSkyLayer(snapshot,right,up,color,detail,128.,std::uint32_t(i%3));
        check(detail.cloud[3] == (i ? 1.F : 0.F));
        if (i) {
            check(detail.cloud[0] == .7F && detail.highlight[0] == 11.3F && detail.highlight[3] == 19.1F);
            check(detail.highCloud[2] == 1.3F && detail.haze[0] == .6F && detail.incident[1] == -.6F);
            check(detail.highCloud[3] == .55F && detail.haze[3] == .95F && detail.incident[3] == .7F);
        }
        check(detail.tint[3] == (i ? 1.7F - 1.F : 0.F) && lights.settings.sky.intensity == 1.F);
        check(frame.irradianceVolume.intensity == (t ? .4F : 1.25F));
        check(detail.effects[3] == float(i%3) && detail.effects[1] == float(i));
        check(detail.particles[0] == float(layer->particleKind) && detail.effects[2] == (i ? .25F : 0.F));
        if (i) {
            check(detail.layers[2] == .85F && detail.zenith[2] == .6F && detail.horizon[3] == .2F);
            check(detail.tint[0] == .3F && detail.effects[0] == .6F);
            writeSkyLayer(snapshot,right,up,color,detail,640.,99);
            check(detail.effects[2] == .25F && detail.effects[3] == 2.F);
        }
        check(runtime.sceneRevision() == revision);
    }
    window->index = 31;
    frame.nodes.erase(frame.nodes.begin() + 1);
    (void)table.apply(frame,runtime);
    check(frame.nodes[3].visible && !frame.nodes[4].visible);
    check(frame.nodes.back().renderComponents == table.skyViews[1].skies[1]);
    for (const char* bad : {"id","missing","shared","member","duplicate","kind","fraction","tint",
                            "density","negative","unknown","disabled","limit","scale"}) {
        auto invalid = data;
        auto& list = invalid["lightingVariants"]["skyViews"];
        auto& row = list["entries"].back();
        const std::string fault(bad);
        if (fault=="id") row["name"]="view-0";
        if (fault=="missing") list["selector"]="missing";
        if (fault=="shared") list["selector"]="control";
        if (fault=="member") row["activeNodes"]={"a"};
        if (fault=="duplicate") row["activeNodes"]={"landmark","landmark"};
        if (fault=="kind") row["sky"]["particleKind"]=7;
        if (fault=="fraction") row["sky"]["particleKind"]=2.5;
        if (fault=="tint") row["sky"]["zenithColor"]={1,2};
        if (fault=="density") row["sky"]["particleDensity"]=1.01;
        if (fault=="scale") row["sky"]["backgroundScale"]=17;
        if (fault=="negative") row["sky"]["cloudSoftness"]=-1;
        if (fault=="unknown") row["sky"]["unregisteredField"]=true;
        if (fault=="disabled") row["sky"]["enabled"]=false;
        if (fault=="limit") list["entries"][32]=Json::object();
        bool rejected = false;
        try { (void)Level::parse(invalid,db); } catch (const std::exception&) { rejected=true; }
        check(rejected);
    }
}

static void testResidentLighting(const AssetDatabase& db, const std::filesystem::path& root) {
    auto data = nlohmann::json::parse(R"({
        "schemaVersion":1,"id":"reading-room","sceneType":"character",
        "resources":[{"id":"panel","asset":"assets:/data.txt"}],
        "nodes":[{"id":"control","components":{"azure.lighting-selector":
            {"type":"azure.lighting-selector","version":1,"data":{"index":0}}}},
            {"id":"a","resourceId":"panel","components":{"azure.renderable":
                {"type":"azure.renderable","version":1,"data":{"visible":true}}}},
            {"id":"b","resourceId":"panel","components":{"azure.renderable":
                {"type":"azure.renderable","version":1,"data":{"visible":true}}}}],
        "lights":[{"id":"lamp","nodeId":"control","intensity":0.6}],
        "irradianceVolume":{"version":2,"enabled":false,"asset":"","intensity":1.25},
        "lightingVariants":{"schemaVersion":1,"selector":"control","entries":[
            {"activeNodes":["a"],"lightingScenario":{"schemaVersion":1,"preset":"study",
                "mainLight":{"direction":[-3,-4,0]},"sky":{"cloudCoverage":0.6},
                "renderSettings":{"shadowFilter":3},
                "interiorLights":[{"id":"lamp","enabled":false}]}},
            {"activeNodes":["b"],"lightingScenario":{"schemaVersion":1,"preset":"rest","irradianceIntensity":0.4,
                "mainLight":{"direction":[0,-4,3]},"sky":{"starIntensity":0.8},
                "renderSettings":{"bloomStrength":0.3,"shadowFilter":1},"interiorLights":[{"id":"lamp","intensity":2,
                    "colorTemperature":2900,"radius":0.7,"falloff":"range-power",
                    "falloffExponent":3.0,"specularScale":0.2}]}}
        ]}})");
    const auto level = Level::parse(data, db);
    check(level.lightingVariants && level.scene.nodes[1].visible && !level.scene.nodes[2].visible);
    testIndependentViews(db,root,data);
    tests::skyMaterialCases(db, data);
    auto authored = data;
    const std::array<float,3> baseColor{.25F,.375F,.625F};
    authored["renderSettings"]["skyColor"] = baseColor;
    auto& rows = authored["lightingVariants"]["entries"];
    rows[0]["lightingScenario"]["sky"].update({{"color",{1,0,0}},{"intensity",2}});
    rows[1]["lightingScenario"]["sky"].update({{"color",{0,0,1}},{"intensity",0}});
    for (int initial : {0,1}) {
        authored["nodes"][0]["components"][ecs::LightingSelector::kTypeId]["data"]["index"] = initial;
        const auto selected = Level::parse(authored,db);
        const auto& sky = selected.scene.nodes.back().renderComponents;
        check(sky == selected.lightingVariants->entries[initial].sky);
        const auto* basis = sky->get<scene::ResidentEnvironment>();
        check(basis && basis->color == baseColor);
        check(selected.scene.renderSettings.sky.intensity == (initial ? 0.F : 2.F));
        auto changed = authored;
        changed["renderSettings"]["skyColor"][1] = .75;
        const auto retinted = Level::parse(changed,db);
        check(selected.resourceKey != retinted.resourceKey && selected.reloadKey() != retinted.reloadKey());
    }
    auto standalone = data;
    standalone["lightingScenario"] = data["lightingVariants"]["entries"][1]["lightingScenario"];
    standalone.erase("lightingVariants");
    const auto single = Level::parse(standalone,db);
    check(single.scene.irradianceVolume.intensity == .4F);
    check(!single.scene.nodes.back().renderComponents->get<scene::ResidentEnvironment>());
    RuntimeLifecycle runtime;
    runtime.loadScene(level.scene);
    const auto controller = runtime.entity("control");
    installComponents(runtime.world(), controller, level.components.at("control"));
    auto* selector = runtime.world().tryGet<ecs::LightingSelector>(controller);
    check(selector);
    auto frame = runtime.snapshotScene();
    const auto revision = runtime.sceneRevision();
    for (int index : {0, 1, 0, 1, 7}) {
        selector->index = index;
        const auto& entry = level.lightingVariants->apply(frame, runtime);
        const bool resting = index == 1;
        check(entry.name == (resting ? "rest" : "study"));
        check(frame.irradianceVolume.intensity == (resting ? .4F : 1.25F));
        check(frame.nodes[1].visible != resting && frame.nodes[2].visible == resting);
        check(frame.lights[0].enabled == resting && frame.lights[0].intensity == (resting ? 2.F : .6F));
        const auto& lamp = frame.lights[0];
        check(lamp.radius == (resting ? .7F : 5.F) && (lamp.color[0] > lamp.color[2]) == resting);
        check(lamp.shape.falloff == (resting ? LightFalloff::RangePower : LightFalloff::Legacy));
        check(lamp.shape.falloffExponent == (resting ? 3.F : 2.F));
        check(lamp.shape.specularScale == (resting ? .2F : 1.F));
        check(frame.lights.back().shape.direction[2] == (resting ? .6F : 0.F));
        check(frame.nodes.back().renderComponents->get<scene::SkyLayer>()->starIntensity == (resting ? .8F : 0.F));
        if (resting) check(entry.settings.bloom.strength == .3F);
        check(entry.settings.shadow.filter ==
              (resting ? MainLightShadowFilter::Nearest : MainLightShadowFilter::Tent3));
        check(runtime.sceneRevision() == revision && level.scene.nodes[1].visible && !level.scene.lights[0].enabled);
    }
    for (const std::string bad : {"entry", "duplicate", "selector", "index", "conflict", "gain", "no-grid",
                                  "radius", "falloff", "falloffExponent", "specularScale", "colorTemperature"}) {
        auto altered = data;
        auto& variants = altered["lightingVariants"];
        // All variants are checked, including ones not selected on load.
        auto& lamp = variants["entries"][1]["lightingScenario"]["interiorLights"][0];
        if (bad == "falloff") lamp[bad] = "unbounded";
        else if (lamp.contains(bad)) lamp[bad] = -1;
        if (bad == "entry") variants["entries"][1]["activeNodes"] = {"missing"};
        if (bad == "gain") variants["entries"][1]["lightingScenario"]["irradianceIntensity"] = -1;
        if (bad == "no-grid") altered.erase("irradianceVolume");
        if (bad == "duplicate") variants["entries"][1]["activeNodes"] = {"a","a"};
        if (bad == "selector") variants["selector"] = "absent";
        if (bad == "index") altered["nodes"][0]["components"]["azure.lighting-selector"]["data"]["index"] = 2;
        if (bad == "conflict") altered["lightingScenario"] = variants["entries"][0]["lightingScenario"];
        bool rejected = false;
        try { (void)Level::parse(altered, db); } catch (const std::exception&) { rejected = true; }
        check(rejected);
    }
}
static void testSharedMaterialBindings(const std::filesystem::path& root) {
    Project::create(root, "Material snapshots");
    AssetDatabase assets(Project::load(root / "project.azureproject"));
    const auto material = root / "assets/shared.azurematerial";
    const auto document = MaterialDocument::defaults("azure.pbr").encode().dump();
    write(material, document);
    assets.refresh();
    const auto uuid = assets.idForPath("assets:/shared.azurematerial");
    SceneDocument scene;
    // The same slot may be overridden across independently baked resources.
    for (int i = 0; i < 18; ++i) {
        const auto key = "mesh-" + std::to_string(i);
        const auto path = root / (key + ".gltf");
        write(path, R"({"asset":{"version":"2.0"},"materials":[{"extras":{"azureSlotId":"shade"}}]})");
        scene.resources.push_back({key, "gltf", path});
        auto& node = scene.nodes.emplace_back();
        node.resourceId = key;
        node.materialSlots["shade"] = uuid;
    }
    scene.nodes.push_back(scene.nodes.front());
    resolveSceneMaterials(scene, assets);
    const auto first = scene.nodes.front().resolvedMaterials.at("shade").fingerprint;
    for (const auto& node : scene.nodes)
        check(node.resolvedMaterials.at("shade").fingerprint == first);

    write(material, document + "\n");
    assets.refresh(true);
    scene.nodes.back().materialSlots["missing"] = uuid;
    bool rejected = false;
    try { resolveSceneMaterials(scene, assets); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && scene.nodes.front().resolvedMaterials.at("shade").fingerprint == first);
    scene.nodes.back().materialSlots.clear();
    resolveSceneMaterials(scene, assets);
    check(scene.nodes.front().resolvedMaterials.at("shade").fingerprint != first);
    check(scene.nodes.back().resolvedMaterials.empty());
}
int main() {
 for (std::size_t n : {1u, 5u, 15u, 16u, 17u, 33u, 313u}) {
  for (std::size_t tail : {0u, 8u}) {
   std::atomic_size_t outstanding{0};
   std::vector<std::size_t> order;
   const auto owner = std::this_thread::get_id();
   detail::decodeAssetWindow(n, 4, tail, [&](std::size_t i) {
       check(++outstanding <= 16);
       if (!i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
       return std::make_unique<std::size_t>(i);
   }, [&](std::size_t i, std::unique_ptr<std::size_t> p) {
       check(std::this_thread::get_id()==owner && order.size()==i && *p==i);
       order.push_back(i);
       --outstanding;
   });
   check(order.size()==n && !outstanding);
  }
 }
 for (bool failInWorker : {true,false}) {
  std::size_t published = 0;
  bool rejected = false;
  try {
   detail::decodeAssetWindow(65, 4, 8, [&](std::size_t i) {
       if (i==64 || (failInWorker && i==3)) throw std::runtime_error(std::to_string(i));
       return i;
   }, [&](std::size_t i, std::size_t) {
       if (!failInWorker && i==3) throw std::runtime_error("3");
       ++published;
   });
  } catch (const std::runtime_error& error) { rejected = std::string(error.what())=="3"; }
  check(rejected && published==3);
 }
 const auto token=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
 auto root=std::filesystem::temp_directory_path()/("azure_asset_level_tests-"+token);
 for(unsigned attempt=0;!std::filesystem::create_directory(root);++attempt)
     root=std::filesystem::temp_directory_path()/("azure_asset_level_tests-"+token+"-"+std::to_string(attempt));
 try {
  Project::create(root,"Assets");auto project=Project::load(root/"project.azureproject");
  testSharedMaterialBindings(root / "materials");
  {
      const auto indexRoot = root / "cold-index";
      Project::create(indexRoot, "Cold index");
      const auto indexProject = Project::load(indexRoot / "project.azureproject");
      for (unsigned i = 0; i < 70; ++i)
          write(indexRoot / "assets" / ("sample-" + std::to_string(i) + ".bin"), std::to_string(i));

      AssetDatabase serial(indexProject);
      serial.refresh(false, [] {});
      AssetDatabase cold(indexProject);
      const auto verifyIndex = [&](const AssetDatabase& candidate) {
          check(candidate.records().size() == serial.records().size());
          for (const auto& [assetId, reference] : serial.records()) {
              const auto& seen = candidate.records().at(assetId);
              check(seen.virtualPath == reference.virtualPath && seen.contentHash == reference.contentHash
                  && seen.fingerprint == reference.fingerprint && seen.dependencies == reference.dependencies);
          }
      };
      cold.refresh();
      verifyIndex(cold);
      check(cold.refreshStatistics().filesRead == serial.refreshStatistics().filesRead);
      check(cold.refreshStatistics().sourceBytesRead == serial.refreshStatistics().sourceBytesRead);

      const auto sidecar = indexRoot / "assets/sample-33.bin.azmeta";
      const auto metaText = [&] {
          std::ifstream stream(sidecar);
          return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
      }();
      write(sidecar, "{ malformed");
      AssetDatabase retry(indexProject);
      bool failed = false;
      try { retry.refresh(); } catch (const std::exception&) { failed = true; }
      check(failed && retry.records().empty() && retry.version() == 0);
      write(sidecar, metaText);
      retry.refresh();
      verifyIndex(retry);
      check(retry.refresh().empty() && retry.refreshStatistics().sourceBytesRead == 0);
  }
  write(root/"assets/data.txt","first");AssetDatabase db(project);db.refresh();
  const nlohmann::json scenarioLevel = {
      {"schemaVersion", 1}, {"id", "scenario-level"}, {"sceneType", "character"},
      {"resources", nlohmann::json::array()},
      {"nodes", nlohmann::json::array()},
      {"lightmapScenarios", {{{"type", "LightmapScenario"}, {"variants", nlohmann::json::array({
          {{"name", "day"}, {"level", "assets:/scene.azurelevel"}},
          {{"name", "sunset"}, {"level", "assets:/lighting-sunset.azurelevel"}},
      })}}}},
  };
  write(root / "assets" / "scene.azurelevel", scenarioLevel.dump());
  write(root / "assets" / "lighting-sunset.azurelevel", scenarioLevel.dump());
  db.refresh(true);
  const auto sunsetLevel = Level::load(root / "assets" / "lighting-sunset.azurelevel", db);
  check(sunsetLevel.scene.renderSettings.sky.mode == SkyMode::Procedural);
  check(sunsetLevel.scene.renderSettings.sky.color[0] > sunsetLevel.scene.renderSettings.sky.color[2] * 4.0F);
  check(sunsetLevel.scene.renderSettings.grade.exposureEv > 0.0F);
  testLightingScenario(db, root);
  checkSurfaceResources(db);
  testResidentLighting(db,root);
  const auto id=db.idForPath("assets:/data.txt");check(!id.empty() && db.readSource(id)=="first");
  // Existing importer-v1 cache keys for "first", empty settings and no dependencies.
  check(db.records().at(id).contentHash == 9932668635479743809ULL);
  check(db.records().at(id).fingerprint == 18445104858649635902ULL);
  check(db.refresh().empty() && db.refreshStatistics().sourceBytesRead==0);
  const auto stamp=std::filesystem::last_write_time(root/"assets/data.txt");
  write(root/"assets/data.txt","other");std::filesystem::last_write_time(root/"assets/data.txt",stamp);
  check(!db.refresh(true).empty() && db.readSource(id)=="other");
  write(root/"assets/data.txt","first");db.refresh(true);
  const auto keptRecords=db.records().size();bool cancelledRefresh=false;
  try{db.refresh(true,[]{throw std::runtime_error("cancelled scan");});}catch(const std::exception&){cancelledRefresh=true;}
  check(cancelledRefresh && db.records().size()==keptRecords && db.readSource(id)=="first");
  for (const std::string filename : {"broken.gltf", "broken.azurelevel"}) {
      const auto path = root / "assets" / filename;
      write(path, "{ broken");
      std::string failure;
      try { db.refresh(true); } catch (const std::exception& error) { failure = error.what(); }
      check(failure.find("assets:/" + filename) != std::string::npos &&
            failure.find("parse error") != std::string::npos);
      check(db.records().size() == keptRecords && db.readSource(id) == "first");
      std::filesystem::remove(path);
      std::filesystem::remove(path.string() + ".azmeta");
  }
  std::filesystem::rename(root/"assets/data.txt",root/"assets/moved.txt");
  std::filesystem::rename(root/"assets/data.txt.azmeta",root/"assets/moved.txt.azmeta");
  db.refresh();check(db.idForPath("assets:/moved.txt")==id && db.resolve(id).filename()=="moved.txt");
  // A cache publisher owns only its unique staging file. Another
  // operation's staging path must survive both publication and failure.
  const auto cachePath=db.cacheFile(id);
  const auto cacheRoot=cachePath.parent_path().parent_path();
  const auto cacheStamp=std::filesystem::file_time_type::clock::now()-std::chrono::hours(24);
  std::filesystem::last_write_time(cacheRoot,cacheStamp);
  AssetDatabase warmDatabase(project);warmDatabase.refresh();
  check(warmDatabase.readSource(id)=="first");
  if(std::filesystem::last_write_time(cacheRoot)!=cacheStamp)
      throw std::runtime_error("Warm refresh must reuse complete cache without creating staging data");
  const auto readCache=[&]{std::ifstream input(cachePath,std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());};
  const auto completePayload=readCache();auto damagedPayload=completePayload;damagedPayload.back()^=1;
  std::ofstream(cachePath,std::ios::binary).write(damagedPayload.data(),damagedPayload.size());
  AssetDatabase repairedDatabase(project);repairedDatabase.refresh();
  check(repairedDatabase.readSource(id)=="first" && readCache()==completePayload);
  const auto parallelRefresh=[&]{
      std::vector<std::future<void>> jobs;
      for(unsigned i=0;i<3;++i)jobs.push_back(std::async(std::launch::async,[&]{
          AssetDatabase candidate(project);candidate.refresh();
          check(candidate.readSource(id)=="first");
      }));
      for(auto& job:jobs)job.get();
      check(readCache()==completePayload);
  };
  std::filesystem::last_write_time(cacheRoot,cacheStamp);parallelRefresh();
  check(std::filesystem::last_write_time(cacheRoot)==cacheStamp);
  std::filesystem::remove(cachePath);parallelRefresh();
#ifdef _WIN32
  // A publisher retains delete access during rename. A cache reader must
  // permit that access while reading the complete immutable file.
  const auto publishingHandle=CreateFileW(cachePath.c_str(),DELETE,
      FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  check(publishingHandle!=INVALID_HANDLE_VALUE);
  std::string concurrentRead;
  try{concurrentRead=db.readSource(id);}catch(...){CloseHandle(publishingHandle);throw;}
  CloseHandle(publishingHandle);check(concurrentRead=="first");
#endif
  const auto foreignTemporary=std::filesystem::path(cachePath.string()+".tmp");
  std::filesystem::remove(cachePath);
  std::filesystem::create_directory(foreignTemporary);
  write(foreignTemporary/"owner.txt","other operation");
  check(db.readSource(id)=="first");
  std::string owner;std::ifstream ownerFile(foreignTemporary/"owner.txt");std::getline(ownerFile,owner);ownerFile.close();
  check(owner=="other operation" && std::filesystem::is_directory(foreignTemporary));
  std::filesystem::remove(cachePath);std::filesystem::create_directory(cachePath);
  bool publicationRejected=false;
  try{AssetDatabase blockedPublisher(project);blockedPublisher.refresh();}
  catch(const std::exception&){publicationRejected=true;}
  check(publicationRejected && std::filesystem::is_directory(cachePath));
  for(const auto& entry:std::filesystem::directory_iterator(cachePath.parent_path().parent_path()))
    if(entry.path().extension()==".tmp")
      throw std::runtime_error("Failed cache publication must clean owned staging files");
  std::filesystem::remove(cachePath);check(db.readSource(id)=="first");
  std::filesystem::remove_all(foreignTemporary);
  write(cachePath,"existing incomplete cache");
  write(root/"assets/moved.txt","changed after snapshot");
  bool stalePublicationRejected=false;
  try{db.readSource(id);}catch(const std::exception&){stalePublicationRejected=true;}
  std::string preserved;std::ifstream priorCache(cachePath);std::getline(priorCache,preserved);priorCache.close();
  check(stalePublicationRejected && preserved=="existing incomplete cache");
  write(root/"assets/moved.txt","first");check(db.readSource(id)=="first");
  write(db.cacheFile(id),"corrupt");check(db.readSource(id)=="first");
  write(root/"assets/moved.txt","second");const auto changed=db.refresh();check(!changed.empty() && db.readSource(id)=="second");
  write(root/"assets/example.azscript",R"({"schemaVersion":1,"type":"Example.Script","assembly":"assets:/moved.txt"})");
  db.refresh();const auto scriptId=db.idForPath("assets:/example.azscript");
  check(db.records().at(scriptId).dependencies==std::vector<std::string>{id});
  write(root/"assets/example.azscript",R"({"schemaVersion":99,"type":"Example.Script"})");
  bool badScript=false;try{db.refresh(true);}catch(const std::exception&){badScript=true;}check(badScript);
  write(root/"assets/example.azscript",R"({"schemaVersion":1,"type":"Example.Script","assembly":"assets:/moved.txt"})");db.refresh();
  auto registry=reflection::makeRuntimeRegistry();ecs::TransformComponent transform;transform.translation={1,2,3};
  const auto component=registry.encode("azure.transform",&transform);
  nlohmann::json prefab={{"schemaVersion",1},{"id","prefab"},{"resources",nlohmann::json::array()},
   {"nodes",nlohmann::json::array({{{"id","node"},{"components",{{"azure.transform",component}}}}})}};
  write(root/"assets/body.azureprefab",prefab.dump());db.refresh();auto prefabId=db.idForPath("assets:/body.azureprefab");
  auto level=nlohmann::json::parse(R"({"schemaVersion":1,"id":"level","sceneType":"sample","resources":[{"id":"mesh","asset":"engine:/assets_public/test_model.gltf"}],"nodes":[],"prefabs":[{"instance":"instance","asset":"placeholder","overrides":{"node":{"components":{"azure.transform":{"data":{"translation":[7,8,9]}}}}}}]})");
  level["prefabs"][0]["asset"]=prefabId;
  ReflectionProbe probe;probe.texture="assets:/moved.txt";probe.halfExtents={3,4,5};probe.blendDistance=.75F;
  level["reflectionProbe"]=probe;
  write(root/"assets/field.aziv","irradiance-source");db.refresh();
  const auto giId=db.idForPath("assets:/field.aziv");
  level["irradianceVolume"]={{"version",2},{"asset",giId},{"intensity",.5},{"enabled",false},
      {"sampling",{{"normalOffset",.25},{"jitterAmplitude",.2},{"phase",49.875}}}};
  FogVolumeData fogVolume;fogVolume.dimensions={1,1,1};fogVolume.rgba16f={0,0,0,0x3c00};
  fogVolume.save(root/"assets/view.azfog");db.refresh();
  const auto fogId=db.idForPath("assets:/view.azfog");
  ViewFogBinding fog;fog.enabled=true;fog.asset=fogId;
  fog.captureView=CameraViewDescriptor{};fog.projection.extent={2560,1440};
  level["viewFog"]=fog;
  level["lights"]=nlohmann::json::array({{{"id","spot"},{"nodeId","instance:node"},
      {"shape",{{"type","spot"},{"direction",{0,0,-1}},{"innerCone",.25},{"outerCone",.5},
          {"falloff","range-power"},{"falloffExponent",3.5}}}}});
  write(root/"assets/start.azurelevel",level.dump());db.refresh();auto parsed=Level::load(root/"assets/start.azurelevel",db);
  check(parsed.scene.nodes.size()==1 && parsed.scene.nodes[0].translation[0]==7);
  check(parsed.scene.reflectionProbe.texture==db.resolve(id).u8string());
  check(parsed.scene.reflectionProbe.halfExtents==probe.halfExtents);
  check(parsed.scene.irradianceVolume.asset==db.resolve(giId).u8string());
  auto defaultVersionLevel=level;
  defaultVersionLevel["irradianceVolume"].erase("version");
  const auto defaultVersionParsed=Level::parse(defaultVersionLevel,db);
  check(defaultVersionParsed.scene.irradianceVolume.asset==db.resolve(giId).u8string());
  check(defaultVersionParsed.scene.irradianceVolume.sampling.normalOffset==.25F);
  auto selectable=level;
  selectable["nodes"].push_back({{"id","selector"},{"resourceId","mesh"}});
  selectable["irradianceVolume"]={{"version",4},{"enabled",true},
      {"variants",nlohmann::json::array({{{"activationNode","selector"},{"asset",giId}}})}};
  auto alternate=Level::parse(selectable,db);
  alternate.save(root/"assets/selectable.azurelevel");
  const auto reloaded=Level::load(root/"assets/selectable.azurelevel",db);
  check(reloaded.scene.irradianceVolume.variants.at(0).asset==db.resolve(giId).u8string());
  check(reloaded.resourceKey!=parsed.resourceKey);
  for(const auto* missing:{"missing","instance:node"}){
      selectable["irradianceVolume"]["variants"][0]["activationNode"]=missing;
      bool refused=false;
      try{(void)Level::parse(selectable,db);}catch(const std::invalid_argument&){refused=true;}
      check(refused);
  }
  check(parsed.scene.irradianceVolume.intensity==.5F && !parsed.scene.irradianceVolume.enabled);
  check(parsed.scene.irradianceVolume.sampling.normalOffset==.25F && parsed.scene.irradianceVolume.sampling.phase==49.875F);
  check(parsed.scene.viewFog.enabled && parsed.scene.viewFog.asset==db.resolve(fogId).u8string());
  check(parsed.scene.renderDescription().viewFog.projection.extent==fog.projection.extent);
  const auto& giDependencies=db.records().at(db.idForPath("assets:/start.azurelevel")).dependencies;
  check(std::find(giDependencies.begin(),giDependencies.end(),giId)!=giDependencies.end());
  check(std::find(giDependencies.begin(),giDependencies.end(),fogId)!=giDependencies.end());
  check(std::find(db.records().at(db.idForPath("assets:/start.azurelevel")).dependencies.begin(),
      db.records().at(db.idForPath("assets:/start.azurelevel")).dependencies.end(),id)!=db.records().at(db.idForPath("assets:/start.azurelevel")).dependencies.end());
  transform.translation={15,16,17};
  parsed.setComponent("instance:node","azure.transform",registry.encode("azure.transform",&transform),db);
  parsed.save(root/"saved.azurelevel");auto reopened=Level::load(root/"saved.azurelevel",db);
  check(reopened.scene.nodes[0].translation[2]==17 && reopened.scene.nodes[0].prefabSource==prefabId);
  check(reopened.scene.reflectionProbe.blendDistance==.75F);
  check(reopened.scene.viewFog.asset==parsed.scene.viewFog.asset);
  const auto fogResourceKey=parsed.resourceKey;
  const auto capturedFogResourceKey=Level::parse(level,db).resourceKey;
  check(Level::parse(level,db).resourceKey==capturedFogResourceKey);
  auto movedFogCapture=level;movedFogCapture["viewFog"]["captureView"]["position"][0]=.25;
  check(Level::parse(movedFogCapture,db).resourceKey!=capturedFogResourceKey);
  auto phasedFog=level;phasedFog["viewFog"]["projection"]["framePhase"]=1;
  check(Level::parse(phasedFog,db).resourceKey!=capturedFogResourceKey);
  auto disabledFog=level;disabledFog["viewFog"]["enabled"]=false;
  check(Level::parse(disabledFog,db).resourceKey!=capturedFogResourceKey);
  auto shiftedFogLens=level;shiftedFogLens["viewFog"]["captureView"]["projectionOffset"][0]=.1;
  check(Level::parse(shiftedFogLens,db).resourceKey!=capturedFogResourceKey);
  fogVolume.rgba16f[0]=0x3800;fogVolume.save(root/"assets/view.azfog");db.refresh();
  check(Level::parse(level,db).resourceKey!=fogResourceKey);
  check(Level::parse(level,db).reloadKey()!=parsed.reloadKey());
  auto changedFog=level;changedFog["viewFog"]["projection"]["framePhase"]=1;
  check(Level::parse(changedFog,db).reloadKey()!=parsed.reloadKey());
  auto analyticLevel=level;
  ViewFogBinding analyticFog;analyticFog.enabled=true;analyticFog.analytic=AnalyticFogSettings{};
  analyticFog.analytic->aerial=ExponentialAerialFog{};analyticFog.analytic->aerial->density=.1F;
  analyticLevel["viewFog"]=analyticFog;const auto analyticParsed=Level::parse(analyticLevel,db);
  check(analyticParsed.scene.viewFog.asset.empty()&&analyticParsed.scene.viewFog.analytic);
  analyticFog.analytic->aerial->density=.2F;analyticLevel["viewFog"]=analyticFog;
  const auto changedAnalytic=Level::parse(analyticLevel,db);
  check(changedAnalytic.resourceKey!=analyticParsed.resourceKey);
  check(changedAnalytic.reloadKey()!=analyticParsed.reloadKey());
  analyticFog.asset=fogId;analyticFog.captureView=CameraViewDescriptor{};analyticLevel["viewFog"]=analyticFog;
  const auto composedParsed=Level::parse(analyticLevel,db);
  check(composedParsed.scene.viewFog.asset==db.resolve(fogId).u8string());
  analyticFog.analytic->aerial->density=.3F;analyticLevel["viewFog"]=analyticFog;
  check(Level::parse(analyticLevel,db).resourceKey!=composedParsed.resourceKey);
  SceneDocument fogScene;fogScene.viewFog=parsed.scene.viewFog;fogScene.viewFog.asset=fogId;
  fogScene.renderSettings.sky.material = decodeSkyMaterial(
      {{"schemaVersion", 1}, {"maps", {{"starMap", {{"asset", id}}}}}});
  fogScene.save(root/"assets/fog.azscene");db.refresh();
  const auto& textFogDependencies=db.records().at(db.idForPath("assets:/fog.azscene")).dependencies;
  check(std::find(textFogDependencies.begin(),textFogDependencies.end(),fogId)!=textFogDependencies.end());
  check(std::find(textFogDependencies.begin(),textFogDependencies.end(),id)!=textFogDependencies.end());
  const auto skyScene = project.loadScene(root/"assets/fog.azscene",db);
  check(skyScene.renderSettings.sky.material->images->files[0]==db.resolve(id));
  std::filesystem::rename(root/"assets/view.azfog",root/"assets/moved-view.azfog");
  std::filesystem::rename(root/"assets/view.azfog.azmeta",root/"assets/moved-view.azfog.azmeta");
  db.refresh();check(Level::parse(level,db).scene.viewFog.asset==db.resolve(fogId).u8string());
  check(db.resolve(fogId).filename()=="moved-view.azfog");
  check(project.loadScene(root/"assets/fog.azscene").viewFog.asset==db.resolve(fogId).u8string());
  auto orientedLevel=level;orientedLevel["irradianceVolume"]["version"]=3;
  orientedLevel["irradianceVolume"]["sampling"]["pixelOrigin"]="bottom-left";
  orientedLevel["irradianceVolume"]["sampling"]["jitterSpace"]="field";
  write(root/"assets/oriented.azurelevel",orientedLevel.dump());db.refresh();
  auto orientedScene=Level::load(root/"assets/oriented.azurelevel",db);
  orientedScene.save(root/"oriented-saved.azurelevel");
  const auto orientedReloaded=Level::load(root/"oriented-saved.azurelevel",db);
  check(orientedReloaded.scene.irradianceVolume.sampling.pixelOrigin==IrradianceQueryParameters::PixelOrigin::BottomLeft);
  check(orientedReloaded.scene.irradianceVolume.sampling.jitterSpace==IrradianceQueryParameters::JitterSpace::Field);
  auto mappedLevel=level;
  mappedLevel["reflectionProbe"]["version"]=3;
  mappedLevel["reflectionProbe"]["lodMapping"]={{"schemaVersion",1},{"kind","logarithmic"},
      {"scale",1.2},{"bias",5},{"minimumRoughness",.001}};
  write(root/"assets/mapped.azurelevel",mappedLevel.dump());db.refresh();
  auto mappedScene=Level::load(root/"assets/mapped.azurelevel",db);mappedScene.save(root/"mapped-saved.azurelevel");
  const auto mappedReopened=Level::load(root/"mapped-saved.azurelevel",db);
  check(mappedReopened.scene.reflectionProbe.lodMapping.has_value());
  check(std::abs(mappedReopened.scene.reflectionProbe.lod(.5F,8)-3.8F)<2e-6F);
  OctahedralEnvironment array;array.layers=2;array.texels={0,0};const auto arrayBytes=array.encode();
  {std::ofstream out(root/"assets/probe.azoa",std::ios::binary);out.write(reinterpret_cast<const char*>(arrayBytes.data()),arrayBytes.size());}
  check(OctahedralEnvironment::load(root/"assets/probe.azoa").layers==2);
  auto fieldLevel=level;ReflectionProbe fieldProbe;fieldProbe.texture="assets:/probe.azoa";fieldProbe.field=ReflectionProbeField{};
  ReflectionProbeVolume room;room.arrayLayer=1;room.fade=.25F;fieldProbe.field->probes.push_back(room);
  fieldLevel["reflectionProbe"]=fieldProbe;write(root/"assets/field.azurelevel",fieldLevel.dump());db.refresh();
  auto fieldScene=Level::load(root/"assets/field.azurelevel",db);fieldScene.save(root/"field-saved.azurelevel");
  const auto fieldReopened=Level::load(root/"field-saved.azurelevel",db);
  check(fieldReopened.scene.reflectionProbe.field&&fieldReopened.scene.reflectionProbe.field->probes.size()==1);
  check(fieldReopened.scene.reflectionProbe.field->probes[0].fade==.25F);
  check(reopened.scene.irradianceVolume.sampling.jitterAmplitude==.2F && reopened.scene.irradianceVolume.sampling.phase==49.875F);
  check(reopened.scene.lights[0].shape.type==LightKind::Spot
      && reopened.scene.lights[0].shape.innerCone==.25F);
  check(reopened.scene.lights[0].shape.falloff==LightFalloff::RangePower
      && reopened.scene.lights[0].shape.falloffExponent==3.5F);
  check(nlohmann::json::object().get<LightShape>().falloff==LightFalloff::Legacy);
  auto punctualDocument=level;
  punctualDocument["lights"][0]["shape"]["falloff"]="inverse-square";
  Level::parse(punctualDocument,db).save(root/"assets/punctual.azurelevel");
  check(Level::load(root/"assets/punctual.azurelevel",db).scene.lights[0].shape.falloff==LightFalloff::InverseSquare);
  auto directional=nlohmann::json{{"type","directional"},{"direction",{0,0,-1}}}.get<LightShape>();
  check(nlohmann::json(directional).at("type")=="directional");
  check(directional.angularWeight({1,0,0})==1.F);
  auto boxed=directional;boxed.specularScale=.195F;
  boxed.influenceBox.enabled=true;boxed.influenceBox.worldToBox[0][3]=3;
  auto boxedDocument=level;boxedDocument["lights"][0]["shape"]=boxed;
  auto boxedLevel=Level::parse(boxedDocument,db);boxedLevel.save(root/"assets/boxed.azurelevel");
  const auto reopenedBox=Level::load(root/"assets/boxed.azurelevel",db).scene.lights[0].shape.influenceBox;
  check(Level::load(root/"assets/boxed.azurelevel",db).scene.lights[0].shape.specularScale==.195F);
  check(reopenedBox.enabled&&reopenedBox.worldToBox[0][3]==3);
  auto characterDocument=level;
  characterDocument["lights"][0]["shape"]={{"type","point"},{"characterResponse",{{"schemaVersion",1},{"diffuseFloor",.25},{"compression",.8}}}};
  auto characterLevel=Level::parse(characterDocument,db);characterLevel.save(root/"assets/character-light.azurelevel");
  const auto characterLight=Level::load(root/"assets/character-light.azurelevel",db).scene.lights[0].shape.characterResponse;
  check(characterLight.present&&characterLight.diffuseFloor==.25F&&characterLight.compression==.8F);
  characterDocument["lights"][0]["shape"]["falloff"]="smooth-inverse-square";
  characterDocument["lights"][0]["shape"]["characterResponse"]["schemaVersion"]=2;
  characterDocument["lights"][0]["shape"]["characterResponse"]["linearLength"]=1;
  auto lineLevel=Level::parse(characterDocument,db);lineLevel.save(root/"assets/line-light.azurelevel");
  const auto lineLight=Level::load(root/"assets/line-light.azurelevel",db).scene.lights[0].shape.characterResponse;
  check(lineLight.present&&lineLight.schemaVersion==2&&lineLight.linearLength==1);
  characterDocument["lights"][0]["shape"]["falloff"]="range-power";
  characterDocument["lights"][0]["shape"]["characterResponse"]={{"schemaVersion",3},{"composition","color-blend"},
      {"strength",.7F},{"facingWeight",.25F},{"projectedDistance",false},{"order",8}};
  auto blendLevel=Level::parse(characterDocument,db);blendLevel.save(root/"assets/blend-light.azurelevel");
  const auto blendLight=Level::load(root/"assets/blend-light.azurelevel",db).scene.lights[0].shape.characterResponse;
  check(blendLight.isColorBlend()&&!blendLight.projectedDistance&&blendLight.strength==.7F&&blendLight.order==8);
  characterDocument["lights"][0]["shape"]["characterResponse"]={{"schemaVersion",4},{"composition","screen-rim"},
      {"offsetScale",.4F},{"surfaceTint",.8F}};
  auto rimLevel=Level::parse(characterDocument,db);rimLevel.save(root/"assets/rim-light.azurelevel");
  const auto rimLight=Level::load(root/"assets/rim-light.azurelevel",db).scene.lights[0].shape.characterResponse;
  check(rimLight.isCharacterOnly()&&rimLight.rimOffsetScale==.4F&&rimLight.rimSurfaceTint==.8F);
  check(!nlohmann::json::object().get<LightShape>().influenceBox.enabled);
  check(nlohmann::json::object().get<LightShape>().specularScale==1.F);
  const auto responseShape=nlohmann::json{{"specularScale",.195F}}.get<LightShape>();
  check(responseShape.specularScale==.195F);
  bool rejectedResponse=false;try{(void)nlohmann::json{{"specularScale",-1}}.get<LightShape>();}catch(const std::exception&){rejectedResponse=true;}
  check(rejectedResponse);
  for(const auto& invalidBox:{nlohmann::json{{"falloffThreshold",-1}},
          nlohmann::json{{"enabled",true},{"worldToBox",{{0,0,0,0},{0,0,0,0},{0,0,0,0}}}}}) {
    bool rejected=false;try{(void)invalidBox.get<LightInfluenceBox>();}catch(const std::exception&){rejected=true;}check(rejected);
  }
  auto directionalDocument=level;
  directionalDocument["lights"][0]["shape"]=directional;
  auto directionalLevel=Level::parse(directionalDocument,db);
  directionalLevel.save(root/"assets/directional.azurelevel");
  check(Level::load(root/"assets/directional.azurelevel",db).scene.lights[0].shape.type==static_cast<LightKind>(2));
  for(const auto& bad : {nlohmann::json{{"falloff","unknown"}},
          nlohmann::json{{"falloff","range-power"},{"falloffExponent",0}}}) {
    bool rejected=false;
    try { (void)bad.get<LightShape>(); } catch(const std::exception&) {rejected=true;}
    check(rejected);
  }
  std::filesystem::create_directory(root/"blocked.azurelevel");
  bool saveFailed=false;try { parsed.save(root/"blocked.azurelevel"); }catch(const std::exception&){saveFailed=true;}
  check(saveFailed && std::filesystem::is_directory(root/"blocked.azurelevel"));
  for(const auto& entry:std::filesystem::directory_iterator(root))
    if(entry.path().filename().string().find(".tmp")!=std::string::npos)
      throw std::runtime_error("Failed level save must clean temporary files");
  write(root/"assets/body.azureprefab",prefab.dump(2));auto dependencyChanges=db.refresh();
  check(std::find(dependencyChanges.begin(),dependencyChanges.end(),db.idForPath("assets:/start.azurelevel"))!=dependencyChanges.end());
  db.writePack(root/"pack");check(AssetDatabase::resolvePack(root/"pack",id).filename()=="moved.txt");
  check(AssetDatabase::resolvePack(root/"pack",giId).filename()=="field.aziv");
  write(root/"pack/assets/moved.txt","damage");bool corrupt=false;try { AssetDatabase::resolvePack(root/"pack",id); } catch (const std::exception&) { corrupt=true; }check(corrupt);
  RuntimeLifecycle runtime;runtime.start();LevelSession session(project,runtime);session.request("assets:/start.azurelevel");
  auto settle=[&]{const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);bool committed=false;
    do{committed=session.poll()||committed;std::this_thread::yield();}while(session.loading()&&std::chrono::steady_clock::now()<end);check(!session.loading());return committed;};
  check(settle() && runtime.snapshotScene().nodes[0].translation[0]==7);
  {
      auto batchLevel = level;
      const auto source = db.resolveReference("engine:/assets_public/test_model.gltf");
      for (int i = 0; i < 17; ++i) {
          const auto name = "batch-" + std::to_string(i);
          std::filesystem::copy_file(source, root / "assets" / (name + ".gltf"));
          batchLevel["resources"].push_back({{"id",name},{"asset","assets:/" + name + ".gltf"}});
      }
      batchLevel["resources"].push_back({{"id","duplicate"},{"asset","assets:/batch-0.gltf"}});
      write(root/"assets/batch.azurelevel", batchLevel.dump());
      session.request("assets:/batch.azurelevel");
      check(settle() && session.current().preparedMeshes.size()==18);
      for (const auto& item : session.current().preparedMeshes) check(item.second != nullptr);
      session.request("assets:/start.azurelevel");
      check(settle());
      const auto revision = session.revision();
      // A valid JSON document reaches the mesh decoder and fails geometry validation.
      write(root/"assets/batch-1.gltf", R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[]}],"scene":0})");
      session.request("assets:/batch.azurelevel");
      check(!settle() && !session.lastError().empty() && session.revision()==revision);
      check(session.currentReference()=="assets:/start.azurelevel");
      std::filesystem::copy_file(source, root/"assets/batch-1.gltf",std::filesystem::copy_options::overwrite_existing);
  }
  const auto reopenRevision=session.revision();
  const auto runtimeRevision=runtime.sceneRevision();
  const auto& authored=session.current();
  const auto moved=runtime.entity(authored.scene.nodes.front().id);
  runtime.world().tryGet<ecs::TransformComponent>(moved)->translation[0]=123;
  session.setPrepareHandler([](const Level&){throw std::runtime_error("Reopen preparation failed");});
  session.request(session.currentReference());
  check(!session.poll() && session.lastError()=="Reopen preparation failed");
  check(session.revision()==reopenRevision && runtime.sceneRevision()==runtimeRevision);
  check(runtime.snapshotScene().nodes.front().translation[0]==123);
  bool borrowed=false;
  session.setPrepareHandler([&](const Level& prepared){borrowed=&prepared==&authored;});
  session.request(session.currentReference());
  check(session.poll() && borrowed && session.lastError().empty());
  check(session.revision()==reopenRevision+1 && runtime.sceneRevision()==runtimeRevision+1);
  check(runtime.snapshotScene().nodes.front().translation[0]==7);
  session.setPrepareHandler({});
  // A file edited after the active database snapshot must not prevent a
  // freshly prepared destination from committing.
  write(root/"assets/moved.txt","edited-before-switch");
  session.request("assets:/startup.azscene");
  check(settle() && session.currentReference()=="assets:/startup.azscene");
  check(session.assets().readSource(id)=="edited-before-switch");
  write(root/"assets/moved.txt","second");session.assets().refresh(true);
  session.request("assets:/start.azurelevel");check(settle());
  session.preload("assets:/startup.azscene");settle();
  check(session.preloaded("assets:/startup.azscene"));
  int uploadPolls=0;
  std::filesystem::copy_file(root/"assets/startup.azscene",root/"assets/preload.azscene");
  session.setPreloadHandler([&](const Level& candidate){
    for(const auto& resource:candidate.scene.resources)
      check(candidate.preparedMeshes.count(resource.path.lexically_normal().generic_string())!=0);
    return ++uploadPolls>=3;});
  session.preload("assets:/preload.azscene");settle();
  check(uploadPolls==3 && session.preloaded("assets:/preload.azscene"));
  session.setReadinessHandler([](const Level&){return false;});
  check(!session.preloaded("assets:/preload.azscene"));
  session.setReadinessHandler({});
  session.setPreloadHandler({});
  write(root/"assets/moved.txt","third");session.assets().refresh(true);
  check(!session.preloaded("assets:/startup.azscene"));
  write(root/"assets/moved.txt","second");session.assets().refresh(true);
  const auto originalRevision=session.revision();session.request("assets:/startup.azscene");session.cancelPending();settle();
  check(session.revision()==originalRevision && runtime.snapshotScene().sceneId=="level");
  session.request("assets:/missing.azurelevel");session.poll();session.cancelPending();settle();
  check(session.lastError().empty() && runtime.snapshotScene().sceneId=="level");
  session.request("assets:/startup.azscene");session.request("assets:/start.azurelevel");settle();
  check(runtime.snapshotScene().sceneId=="level");
  session.setPrepareHandler([](const Level&) { throw std::runtime_error("GPU preparation failed"); });
  session.request("assets:/startup.azscene");check(!settle() && runtime.snapshotScene().sceneId=="level");
  session.setPrepareHandler({});
  const auto before=runtime.world().entityCount();session.request("assets:/missing.azurelevel");check(!settle());
  check(!session.lastError().empty() && runtime.world().entityCount()==before);
  auto broken=level;broken["prefabs"][0]["overrides"]["unknown"]={{"name","bad"}};write(root/"bad.azurelevel",broken.dump());
  bool bad=false;try { Level::load(root/"bad.azurelevel",db); }catch(const std::exception&){bad=true;}check(bad);
  write(root/"assets/cycle.azureprefab",prefab.dump());
  write(root/"assets/cycle.azureprefab.azmeta",R"({"schemaVersion":1,"id":"ffffffff-ffff-4fff-8fff-ffffffffffff"})");
  db.refresh();auto cycleId=db.idForPath("assets:/cycle.azureprefab");
  auto cycle=prefab;cycle["prefabs"]=nlohmann::json::array({{{"asset",cycleId},{"instance","cycle"}}});
  write(root/"assets/cycle.azureprefab",cycle.dump());
  write(root/"assets/moved.txt","uncommitted");
  bool cycleRejected=false;try { db.refresh(); }catch(const std::exception&){cycleRejected=true;}
  check(cycleRejected && db.readSource(id)=="second");
  std::cout << "Asset relocation, cache repair, dependencies, prefab overrides, pack and transactional level switch passed\n";
 } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';std::filesystem::remove_all(root);return 1;}
 std::filesystem::remove_all(root);
}

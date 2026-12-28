#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/ScriptRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "resources/ResourceLocator.hpp"
#include <RmlUi/Core/RenderInterface.h>
#include <algorithm>
#include <cmath>
#include <string_view>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <chrono>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
std::size_t privateMemoryBytes(){
 PROCESS_MEMORY_COUNTERS_EX counters{};counters.cb=sizeof(counters);
 if(!K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof(counters)))
  throw std::runtime_error("Cannot observe script process memory");
 return counters.PrivateUsage;
}
#endif
using namespace azurerender;
void check(bool value) { if(!value)throw std::runtime_error("Script runtime contract failed"); }
void write(const std::filesystem::path& p,const std::string& data){std::ofstream(p)<<data;}
void checkScriptLevelControl(Project project){
  const auto& assets=project.mounts.at("assets");
  write(assets/"entry.azurelevel",R"({"schemaVersion":1,"id":"entry","resources":[],"nodes":[{"id":"entry","components":{"azure.script":{"type":"azure.script","version":1,"data":{"asset":"assets:/entry.lua"}}}}]})");
  write(assets/"room.azurelevel",R"({"schemaVersion":1,"id":"room","resources":[],"nodes":[]})");
  write(assets/"entry.lua",R"(
local room = "assets:/room.azurelevel"
local stage = 0
function update()
    if stage == 0 then
        self:preload_level(room)
        self:cancel_level_load()
        self:preload_level("assets:/missing.azurelevel")
        stage = 1
    elseif stage == 1 and self:level_load_error() ~= "" then
        assert(not self:level_ready(room))
        self:preload_level(room)
        stage = 2
    elseif stage == 2 and self:level_ready(room) then
        assert(self:level_load_error() == "")
        self:load_level(room)
        stage = 3
    end
end)");
  project.startupScene="assets:/entry.azurelevel";
  RuntimeLifecycle runtime;runtime.start();
  LevelSession levels(project,runtime);
  GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
  ScriptRuntime scripts(runtime,game,levels.assets());
  scripts.setLevelSession(levels);
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
  while(levels.revision()==1 && scripts.errors().empty() && std::chrono::steady_clock::now()<deadline){
    levels.poll();scripts.update(1.0/60.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if(!scripts.errors().empty())throw std::runtime_error(scripts.errors().front());
  check(levels.revision()==2 && levels.current().scene.sceneId=="room" && levels.lastError().empty());
}
void checkPlayerExit(Project project) {
    const auto script=project.mounts.at("assets")/"exit-request.lua";
    write(script,"function update(dt) self:request_player_exit();error('rollback') end");
    AssetDatabase assets(project);assets.refresh();
    RuntimeLifecycle runtime;SceneDocument scene;SceneNode node;node.id="exit-request";scene.nodes.push_back(node);
    runtime.loadScene(scene);runtime.start();GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
    runtime.world().addComponent(runtime.entity(node.id),game::Script{"assets:/exit-request.lua",true});
    ScriptRuntime scripts(runtime,game,assets);
    scripts.update(1.0/60.0);
    check(!game.takePlayerExitRequest() && !scripts.errors().empty());
    write(script,"function update(dt) self:request_player_exit() end");
    scripts.reloadChanged();scripts.update(1.0/60.0);
    check(game.takePlayerExitRequest() && !game.takePlayerExitRequest());
    write(script,"function update(dt) end;function shutdown() self:request_player_exit() end");
    scripts.reloadChanged();scripts.update(1.0/60.0);
    check(!game.takePlayerExitRequest());
    scripts.shutdown();check(!game.takePlayerExitRequest());
}
void checkScriptLibraries(Project project) {
    const auto& assets=project.mounts.at("assets");
    const auto level=assets/"library-fixture.azurelevel";
    const auto manifest=assets/"test.azlualibs";
    const auto library=assets/"test-a.lua";
    write(level,R"({"schemaVersion":1,"id":"library-fixture","resources":[],"nodes":[
        {"id":"library-client","components":{"azure.script":{"type":"azure.script","version":2,
        "data":{"asset":"assets:/test-entry.lua","librarySet":"assets:/test.azlualibs"}}}},
        {"id":"standalone","components":{"azure.script":{"type":"azure.script","version":1,
        "data":{"asset":"assets:/test-legacy.lua"}}}}
    ]})");
    write(manifest,R"({"schemaVersion":1,"libraries":["assets:/test-a.lua","assets:/test-b.lua"]})");
    write(library,"function base() return 4 end");
    write(assets/"test-b.lua","local start=base(); function value() return start+2 end");
    write(assets/"test-entry.lua",R"(function update(dt)
        self:set('azure.transform','translation',{value(),0,0})
    end)");
    write(assets/"test-legacy.lua",R"(function update(dt) assert(base==nil and value==nil and datasets==nil) end)");
    project.startupScene="assets:/library-fixture.azurelevel";

    RuntimeLifecycle runtime;
    runtime.start();
    ProjectStartup startup(project);
    LevelSession levels(startup,runtime);
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    auto scripts=application::scripts(project,runtime,game,levels.assets());
    scripts->setLevelSession(levels);
    const auto entity=runtime.entity("library-client");
    const auto translation=[&] {
        scripts->fixedStep(1.0/60.0);
        return runtime.world().tryGet<ecs::TransformComponent>(entity)->translation[0];
    };
    check(translation()==6 && scripts->errors().empty() && scripts->activeCount()==2);
    const auto& records=levels.assets().records();
    const auto manifestId=levels.assets().idForPath("assets:/test.azlualibs");
    const auto& levelDependencies=records.at(levels.assets().idForPath(project.startupScene)).dependencies;
    check(std::find(levelDependencies.begin(),levelDependencies.end(),manifestId)!=levelDependencies.end());
    check(records.at(manifestId).dependencies.size()==2);

    write(library,"function base() return 9 end");
    scripts->reloadChanged();
    check(translation()==11 && scripts->errors().empty());
    write(library,"function base(");
    scripts->reloadChanged();
    check(translation()==11 && scripts->activeCount()==2 && !scripts->errors().empty());
    std::filesystem::remove(library);
    scripts->reloadChanged();
    check(translation()==11 && scripts->errors().back().find("test-a.lua")!=std::string::npos);
    write(library,"function base() return 10 end");
    scripts->reloadChanged();
    check(translation()==12 && scripts->activeCount()==2);
}
void checkWatch(Project project) {
    const auto& assets = project.mounts.at("assets");
    const auto file = assets / "watch.lua";
    write(assets / "watch.azurelevel", R"({"schemaVersion":1,"id":"watch","resources":[],"nodes":[
        {"id":"north","components":{"azure.script":{"type":"azure.script","version":1,"data":{"asset":"assets:/watch.lua"}}}},
        {"id":"south","components":{"azure.script":{"type":"azure.script","version":1,"data":{"asset":"assets:/watch.lua"}}}}
    ]})");
    project.startupScene = "assets:/watch.azurelevel";
    write(file, "assert(editor_watch == nil)");
    RuntimeLifecycle runtime;
    runtime.start();
    LevelSession levels(project, runtime);
    GameRuntime game(runtime, application::systems(), application::configuration(project));
    auto make = [&] {
        auto scripts = application::scripts(project, runtime, game, levels.assets());
        scripts->setLevelSession(levels);
        return scripts;
    };

    auto player = make();
    player->fixedStep(0);
    auto& disabled = dynamic_cast<IScriptWatch&>(*player);
    check(!disabled.captureWatch().enabled && !disabled.pinWatchReference());
    check(player->activeCount() == 2 && player->errors().empty());
    try { disabled.enableWatch(); throw std::runtime_error("Late inspector accepted"); }
    catch (const std::logic_error&) {}
    player->shutdown();

    write(file, R"(
        local private = "invisible"
        local bag = {coins=9007199254740993, found=false, ratio=2.5, title="\xE8\xB4\xA7\xE7\x89\xA9"}
        bag.nested = bag
        editor_watch.bag = bag
        editor_watch["bag.coins"] = "top"
        editor_watch.missing = function() error("observed a function") end
        editor_watch.invalid = 0/0
        editor_watch.infinity = math.huge
        editor_watch.binary = "\255"
        editor_watch.nul = "before\0after"
        editor_watch.oversize = string.rep("a",257)
        editor_watch[1] = "no numeric keys"
        editor_watch[string.rep("a",65)] = "no long keys"
        editor_watch.proxy = self
        function update()
            bag.coins = bag.coins + 1
            bag.found = not bag.found
        end
    )");
    auto scripts = make();
    auto& inspect = dynamic_cast<IScriptWatch&>(*scripts);
    inspect.enableWatch();
    check(!inspect.pinWatchReference());
    scripts->fixedStep(0.01);
    check(scripts->errors().empty() && scripts->activeCount() == 2 && inspect.pinWatchReference());
    const auto& first = *inspect.watchReference();
    check(first.enabled && !first.truncated && first.fields.size() == 10 && first.skipped == 18);
    for (const auto* node : {"north", "south"}) {
        const auto value = [&](const std::string& name) -> const auto& {
            return first.fields.at({node, "assets:/watch.lua", "bag", name});
        };
        check(std::get<std::int64_t>(value("coins")) == 9007199254740994LL);
        check(std::get<bool>(value("found")) && std::get<double>(value("ratio")) == 2.5);
        check(std::get<std::string>(value("title")) == "\xE8\xB4\xA7\xE7\x89\xA9");
        check(std::get<std::string>(first.fields.at({node, "assets:/watch.lua", "", "bag.coins"})) == "top");
    }
    const ScriptWatchKey key{"north", "assets:/watch.lua", "bag", "coins"};
    for (int i = 0; i < 100; ++i) check(inspect.captureWatch().fields.at(key) == first.fields.at(key));
    check(scripts->errors().empty());
    scripts->fixedStep(0.01);
    check(std::get<std::int64_t>(inspect.captureWatch().fields.at(key)) == 9007199254740995LL);
    check(std::get<std::int64_t>(first.fields.at(key)) == 9007199254740994LL);
    write(file, "error('incomplete source')");
    scripts->reloadChanged();
    check(!scripts->errors().empty() && inspect.captureWatch().fields.size() == 10);
    write(file, "for i=1,400 do editor_watch['v'..tostring(i)] = i end");
    scripts->reloadChanged();
    for (int i = 0; i < 16; ++i) {
        const auto captured = inspect.captureWatch();
        check(captured.truncated && captured.fields.size() == 256);
    }
    check(!inspect.pinWatchReference() && inspect.watchReference()->fields.count(key));
    write(file, "editor_watch = false");
    scripts->reloadChanged();
    check(inspect.captureWatch().skipped == 2 && inspect.captureWatch().fields.empty());
    write(file, "editor_watch.value = 'ready'");
    scripts->reloadChanged();
    check(inspect.captureWatch().fields.size() == 2);
    inspect.clearWatchReference();
    check(!inspect.watchReference() && inspect.pinWatchReference());
    scripts->shutdown();
    check(!inspect.watchReference() && !inspect.captureWatch().enabled);
    runtime.stop();
}

void checkDataLibraries(Project project) {
    const auto& assets=project.mounts.at("assets");
    const auto manifest=assets/"catalog.azlualibs";
    const auto table=assets/"costs.azluadata";
    const std::string definition=R"({"schemaVersion":2,"libraries":["assets:/prices.lua"],
        "tables":[{"name":"prices","asset":"assets:/costs.azluadata"},
                  {"name":"labels","asset":"assets:/labels.azluadata"}]})";
    write(manifest,definition);
    write(assets/"labels.azluadata",R"({"schemaVersion":1,"value":{"title":"\u8d27\u7269","flag":true,
        "code":9007199254740993,"limits":[-9223372036854775808,9223372036854775807,1.25e30]}})");
    write(table,R"({"schemaVersion":1,"value":[2,3.25]})");
    write(assets/"prices.lua",R"(
        assert(datasets.labels.title == "\xE8\xB4\xA7\xE7\x89\xA9" and datasets.labels.flag)
        assert(datasets.labels.code == 9007199254740993 and math.type(datasets.labels.code)=="integer")
        local limits = datasets.labels.limits
        assert(limits[1] == math.mininteger and limits[2] == math.maxinteger and limits[3] == 1.25e30)
        local price = datasets.prices[1] + datasets.prices[2]
        datasets.prices[1] = 999
        function total() return price end
    )");
    write(assets/"client.lua",R"(
        function init()
            self:set('azure.transform','translation',{total(),0,0})
            assert(total() < 100)
        end
    )");
    write(assets/"catalog.azurelevel",R"({"schemaVersion":1,"id":"catalog","resources":[],"nodes":[
        {"id":"shop","components":{"azure.script":{"type":"azure.script","version":2,
        "data":{"asset":"assets:/client.lua","librarySet":"assets:/catalog.azlualibs"}}}},
        {"id":"preview","components":{"azure.script":{"type":"azure.script","version":2,
        "data":{"asset":"assets:/client.lua","librarySet":"assets:/catalog.azlualibs"}}}}
    ]})");
    project.startupScene="assets:/catalog.azurelevel";
    RuntimeLifecycle runtime;
    runtime.start();
    LevelSession levels(project,runtime);
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    auto scripts=application::scripts(project,runtime,game,levels.assets());
    scripts->setLevelSession(levels);
    const auto verify=[&](float expected) {
        scripts->fixedStep(1.0/60);
        check(scripts->activeCount()==2);
        for(const auto* name:{"shop","preview"})
            check(runtime.world().tryGet<ecs::TransformComponent>(runtime.entity(name))->translation[0]==expected);
    };
    verify(5.25f);
    check(scripts->errors().empty());
    const auto& dependencies=levels.assets().records().at(levels.assets().idForPath("assets:/catalog.azlualibs")).dependencies;
    check(dependencies.size()==3);
    for (const auto* file:{"assets:/prices.lua","assets:/costs.azluadata","assets:/labels.azluadata"})
        check(std::find(dependencies.begin(),dependencies.end(),levels.assets().idForPath(file))!=dependencies.end());

    // Reload a table without changing any Lua source. A rejected candidate keeps both live instances.
    const auto reject=[&](const std::string& input,const char* reason){
        write(table,input);
        const auto previous=scripts->errors().size();
        scripts->reloadChanged();
        verify(5.25f);
        check(scripts->errors().size()>previous && scripts->errors().back().find(reason)!=std::string::npos);
    };
    reject(R"({"schemaVersion":2,"value":[]})","costs.azluadata");
    reject(R"({"schemaVersion":1,"value":[9223372036854775808]})","integer out of range");
    reject(R"({"schemaVersion":1,"value":[1,null]})","cannot contain null");
    reject(R"({"schemaVersion":1,"value":[18446744073709551616]})","integer out of range");
    reject(R"({"schemaVersion":1,"value":{"a":1,"a":2}})","Duplicate Lua data key");
    reject(R"({"schemaVersion":1,"value":[-9223372036854775809]})","integer out of range");
    reject(R"({"schemaVersion":1,"value":[1.0e400]})","costs.azluadata");
    reject(R"({"schemaVersion":1,"value":[1,2]})" " extra","costs.azluadata");
    reject(R"({"schemaVersion":1,"value":)" + std::string(40,'[') + "1" + std::string(40,']') + "}","costs.azluadata");
    reject(std::string(4*1024*1024+1,' '),"costs.azluadata");
    reject(R"({"schemaVersion":1,"value":[100,1]})","assertion failed");
    write(manifest,R"({"schemaVersion":2,"libraries":[],"tables":[
        {"name":"prices","asset":"assets:/costs.azluadata"},{"name":"prices","asset":"assets:/labels.azluadata"}]})");
    scripts->reloadChanged();
    verify(5.25f);
    check(scripts->errors().back().find("prices")!=std::string::npos);
    write(manifest,definition);
    write(table,R"({"schemaVersion":1,"value":[4,5.25]})"+std::string(1024*1024,' '));
    scripts->reloadChanged();
    verify(9.25f);
    // A preview belongs to a single backend instance. Only its exact mounted
    // table is frozen. Other tables and library code keep reloading.
    constexpr auto costs = "assets:/costs.azluadata";
    const std::string sample = R"({"schemaVersion":1,"value":[10,2.5]})";
    const auto rejectPreview = [&](const std::string& name, const std::string& bytes) {
        try {
            scripts->setPreviewDataset({name, bytes});
        } catch (const std::exception&) { return; }
        throw std::runtime_error("Invalid or late dataset preview accepted");
    };
    rejectPreview(costs, sample);
    scripts.reset();
    scripts = application::scripts(project, runtime, game, levels.assets());
    scripts->setLevelSession(levels);
    rejectPreview("assets:/client.lua", sample);
    rejectPreview("assets:/missing.azluadata", sample);
    rejectPreview("costs.azluadata", sample);
    rejectPreview(costs, R"({"schemaVersion":1,"value":[9223372036854775808]})");
    rejectPreview(costs, R"({"schemaVersion":1,"value":{"a":2,"a":1}})");
    rejectPreview(costs, sample + std::string(4*1024*1024, ' '));
    const auto stamp = std::filesystem::last_write_time(table);
    check(scripts->setPreviewDataset({costs, sample}));
    rejectPreview(costs, sample);
    verify(12.5f);
    check(std::filesystem::last_write_time(table) == stamp);
    write(table, R"({"schemaVersion":1,"value":[3,4]})");
    scripts->reloadChanged();
    verify(12.5f);
    write(assets/"prices.lua", R"(function total() return datasets.prices[1] + datasets.labels.extra end)");
    write(assets/"labels.azluadata", R"({"schemaVersion":1,"value":{"extra":7}})");
    scripts->reloadChanged();
    verify(17.f);
    write(assets/"labels.azluadata", R"({"schemaVersion":1,"value":{"extra":5}})");
    scripts->reloadChanged();
    verify(15.f);
    check(scripts->errors().empty());
    scripts.reset();
    scripts = application::scripts(project, runtime, game, levels.assets());
    scripts->setLevelSession(levels);
    verify(8.f);
    std::cout<<"Lua data libraries, dependency records, independent state and transactional reload passed\n";
}
void checkModularTables(Project project) {
    const auto& assets=project.mounts.at("assets");
    const auto config=assets/"parts.azlualibs";
    const auto second=assets/"south.azluadata";
    const std::string header=R"({"schemaVersion":1,"value":{"unit":10}})";
    const auto part=[](const std::string& key,int n) {
        const std::string data(2200000,'K');
        return nlohmann::json{{"schemaVersion",1},{"value",{
            {"items",nlohmann::json::array({{{"number",n},{"caption",data}}})},
            {"labels",{{key,n}}}}}}.dump();
    };
    write(assets/"inventory.azluadata",header);
    write(assets/"north.azluadata",part("n",4));
    write(second,part("s",2));
    write(config,R"({"schemaVersion":2,"libraries":[],"tables":[{"name":"goods",
        "asset":"assets:/inventory.azluadata","modules":["assets:/north.azluadata","assets:/south.azluadata"]}]})");
    write(assets/"parts.lua",R"(
        function init()
            local g=datasets.goods
            assert(#g.items==2 and g.items[1].number==g.labels.n and g.items[2].number==g.labels.s)
            assert(#g.items[1].caption==2200000 and #g.items[2].caption==2200000)
            self:set("azure.transform","translation",{g.unit*g.items[1].number+g.items[2].number,0,0})
        end
    )");
    write(assets/"parts.azurelevel",R"({"schemaVersion":1,"id":"parts","resources":[],"nodes":[
        {"id":"shop","components":{"azure.script":{"type":"azure.script","version":2,
        "data":{"asset":"assets:/parts.lua","librarySet":"assets:/parts.azlualibs"}}}}
    ]})");
    project.startupScene="assets:/parts.azurelevel";
    RuntimeLifecycle runtime;
    runtime.start();
    LevelSession levels(project,runtime);
    const auto& db=levels.assets();
    const auto& deps=db.records().at(db.idForPath("assets:/parts.azlualibs")).dependencies;
    check(deps.size()==3 && std::find(deps.begin(),deps.end(),db.idForPath("assets:/north.azluadata"))!=deps.end());
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    auto scripts=application::scripts(project,runtime,game,levels.assets());
    scripts->setLevelSession(levels);
    const auto verify=[&](float expected) {
        scripts->reloadChanged();
        scripts->fixedStep(1./60);
        check(scripts->activeCount()==1);
        check(runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("shop"))->translation[0]==expected);
    };
    verify(42);
    check(scripts->errors().empty());
    const auto reject=[&](const std::string& input) {
        const auto before=scripts->errors().size();
        write(second,input);
        verify(42);
        check(scripts->errors().size()>before && scripts->errors().back().find("south.azluadata")!=std::string::npos);
    };
    reject(part("n",8)); // a duplicate map entry must not shadow a sibling
    reject(R"({"schemaVersion":1,"value":{"items":{}}})");
    reject(R"({"schemaVersion":1,"value":{"unit":99}})");
    reject(std::string(4*1024*1024+1,' '));
    write(second,part("s",3));
    verify(43);
    auto restart = [&] {
        scripts.reset();
        scripts=application::scripts(project,runtime,game,levels.assets());
        scripts->setLevelSession(levels);
    };
    restart();
    check(scripts->setPreviewDataset({"assets:/inventory.azluadata",header,
        {{"assets:/north.azluadata",part("n",6)},{"assets:/south.azluadata",part("s",1)}}}));
    verify(61);
    write(second,part("s",7));
    verify(61);
    check(scripts->errors().empty());
    restart();
    check(scripts->setPreviewDataset({"assets:/inventory.azluadata",header,
        {{"assets:/south.azluadata",part("s",9)},{"assets:/north.azluadata",part("n",2)}}}));
    scripts->fixedStep(1./60);
    check(!scripts->activeCount() && !scripts->errors().empty() &&
          scripts->errors().back().find("manifest")!=std::string::npos);
    restart();
    verify(47);
    // Reject an aliased path and an undeclared extra table key.
    const auto invalid=[&](const std::string& modules) {
        const auto before=scripts->errors().size();
        write(config,R"({"schemaVersion":2,"libraries":[],"tables":[{"name":"goods",
            "asset":"assets:/inventory.azluadata","modules":)"+modules+"}]}");
        verify(47);
        check(scripts->errors().size()>before);
    };
    invalid("[]");
    invalid(R"(["assets:/north.azluadata","assets:/north.azluadata"])");
    invalid(R"(["assets:/x/../south.azluadata"])");
    invalid(R"(["assets:/parts.lua"])");
    write(config,R"({"schemaVersion":2,"libraries":[],"tables":[{"name":"goods",
        "asset":"assets:/inventory.azluadata","modules":["assets:/north.azluadata","assets:/south.azluadata"]}]})");
    std::cout<<"Modular tables over 4 MiB, dependency discovery, ordering and rejected reloads passed\n";
}

class RoomUiRenderer final : public Rml::RenderInterface {
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>,Rml::Span<const int>) override { return 1; }
    void RenderGeometry(Rml::CompiledGeometryHandle,Rml::Vector2f,Rml::TextureHandle) override {}
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i&,const Rml::String&) override { return 0; }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>,Rml::Vector2i) override { return 1; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};
void checkLayeredCommands(Project project) {
    const auto& assets = project.mounts.at("assets");
    const auto path = assets / "layers.azure2d";
    write(assets / "dialog.rml", R"(<rml><head><style>body{font-family:AzureGame;}</style></head>
        <body><div id="dialog">Start</div></body></rml>)");
    write(path, R"({"schemaVersion":2,"size":[640,360],"ui":"dialog.rml",
        "lights":[{"kind":"point","vector":[60,70,300],"range":600,"color":[1,1,1]}],
        "items":[{"kind":"rectangle","id":"paper","rect":[90,20,480,320],"depth":0.4}]})");
    write(assets / "layers.lua", R"(
        local tick = 0
        function update(dt)
            tick = tick + 1
            if tick == 1 then
                self:ui_layers({{"camera",5,-2},{"zoom",1.2},{"pose","paper",2,3,0.8,1.1,0},
                    {"rain",0.75},{"light",0,40,80,600},{"whiteBalance",20,-15},{"bloomSoftKnee",0.6},
                    {"gradeLift",0.125,-0.25,0},{"gradeGamma",1,1.25,0.75},{"lensRain",0},{"lensRadius",3},
                    {"bloomScatter",0.3},{"bloomStrength",0.4},{"exposure",-0.2}})
                self:ui_text("dialog","Ready")
            elseif tick == 2 then
                self:ui_layers({{"rain",0.25}})
            else
                self:ui_layers({{"reset"},{"rain",1},{"pose","paper",5,5,1,1,9}})
            end
        end)");
    AssetDatabase database(project);
    database.refresh();
    RoomUiRenderer renderer;
    const auto plainPath = assets / "plain-layers.azure2d";
    write(plainPath, R"({"schemaVersion":2,"size":[32,16],"items":[
        {"kind":"rectangle","id":"plain","rect":[0,0,32,16]}]})");
    {
        GameUi plain(plainPath, {}, renderer);
        check(plain.layers() && plain.layers()->ui.empty());
        plain.layeredState().zoom = 2.F;
        plain.resize(160,90,1);
        plain.character(U'A');
        check(!plain.wantsNavigationKey(32) && !plain.key(257,true) && !plain.wantsKeyboard() &&
              !plain.wantsPointer(8,8) && !plain.pointer(8,8,true) && !plain.wheel(8,8,0,1));
        plain.update(0);
        plain.render();
    }
    GameUi ui(path, ResourceLocator{}.publicAsset("fonts/LatoLatin-Regular.ttf"), renderer);
    check(ui.layeredState().zoom == 1.F && ui.layeredState().poses.empty());
    RuntimeLifecycle runtime;
    SceneDocument scene;
    SceneNode node;
    node.id = "controller";
    scene.nodes.push_back(node);
    runtime.loadScene(scene);
    runtime.start();
    GameRuntime game(runtime, application::systems(), application::legacyConfiguration());
    runtime.world().addComponent(runtime.entity(node.id), game::Script{"assets:/layers.lua",true});
    ScriptRuntime scripts(runtime,game,database);
    scripts.setUiProvider([&]{return &ui;});
    scripts.setUiHandler([&](std::string id, std::string value){ ui.setText(id,value); });
    scripts.update(1.0/60.0);
    ui.update(1.0/60.0);
    ui.render();
    if (!scripts.errors().empty()) throw std::runtime_error(scripts.errors().front());
    const auto& state = ui.layeredState();
    check(ui.text("dialog") == "Ready" && state.camera[0] == 5 && state.poses.at("paper").opacity == .8F &&
          state.rain == .75F && state.lightVectors.at(0)[2] == 600 && state.post.exposure == -.2F &&
          state.post.whiteBalance.value()[1] == -15.F && state.post.bloomSoftKnee == .6F &&
          state.post.lift.value()[1] == -.25F && state.post.gamma.value()[2] == .75F &&
          state.post.lensRain == 0.F && state.post.lensRadius == 3.F);
    scripts.update(1.0/60.0);
    check(scripts.errors().empty() && state.rain == .25F && state.camera[0] == 5);
    write(assets / "layers.lua", R"(
        function init()
            self:ui_layers({{"rain",1}})
            self:ui_layers({{"pose","unknown",0,0,1,1,0}})
        end)");
    scripts.reloadChanged();
    runtime.beginFrame(0);
    check(!scripts.errors().empty() && scripts.activeCount() == 1 && state.rain == .25F);
    const auto errors = scripts.errors().size();
    scripts.update(1.0/60.0);
    check(scripts.errors().size() > errors && state.rain == .25F && state.poses.at("paper").offset[0] == 2);
}
void enterRoom(LevelSession& levels) {
    levels.request("assets:/room.azurelevel");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(levels.revision()==1 && levels.lastError().empty() && std::chrono::steady_clock::now()<deadline){
        levels.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(levels.revision()==2 && levels.current().scene.sceneId=="room" && levels.lastError().empty());
}
bool cupVisible(RuntimeLifecycle& runtime,const char* id) {
    const auto* renderable=runtime.world().tryGet<ecs::RenderableComponent>(runtime.entity(id));
    if(!renderable)throw std::runtime_error(std::string("Missing room cup: ")+id);
    return renderable->visible;
}
void checkRoomGameplay(const std::filesystem::path& source,const std::filesystem::path& root) {
    std::filesystem::create_directories(root);
    std::filesystem::copy(source/"assets",root/"assets",std::filesystem::copy_options::recursive);
    std::filesystem::copy_file(source/"project.azureproject",root/"project.azureproject");
    const auto project=Project::load(root/"project.azureproject");
    const ProjectStartup startup(project);
    RuntimeLifecycle runtime;
    runtime.start();
    LevelSession levels(startup,runtime);
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    std::map<std::string,std::string> labels;
    std::vector<std::string> emittedActions;
    RoomUiRenderer renderer;
    GameUi ui(project.resolve("assets:/timer.rml"),ResourceLocator{}.publicAsset("fonts/LatoLatin-Regular.ttf"),renderer);
    ui.resize(1280,720,1.0F);
    ui.setActionHandler([&](std::string action){
        check(game.input().activate(action));
        emittedActions.push_back(std::move(action));
    });
    auto save=std::make_shared<ProjectSaveStore>(root/"profile",project.id);
    const auto oldWork=nlohmann::json::parse(R"([1,[["2025",[["0102",42]]]]])");
    save->write("work-calendar",oldWork);
    PresentationRuntime presentation(runtime,levels.assets(),false);
    auto scripts=application::scripts(project,runtime,game,levels.assets());
    scripts->setLevelSession(levels);
    scripts->setAudioTransport(presentation);
    scripts->setSaveStore(save);
    scripts->setUiProvider([&]{return &ui;});
    scripts->setUiHandler([&](std::string id,std::string text){
        ui.setText(id,text);
        labels.insert_or_assign(std::move(id),std::move(text));
    });
    enterRoom(levels);
    game.setBeforeStep([&](double delta){scripts->fixedStep(delta);});
    const auto tick=[&]{
        const auto elapsed=game.advance(1.0/60.0);
        presentation.update(elapsed);
        ui.update(elapsed);
        if(!scripts->errors().empty())throw std::runtime_error(scripts->errors().front());
    };
    const auto click=[&](const char* id,const char* action=nullptr){
        ui.update(1.0/60.0);
        const auto bounds=ui.bounds(id);
        if(!(bounds[2]>0 && bounds[3]>0))
            throw std::runtime_error(std::string("Room UI control has no layout: ")+id);
        const auto x=static_cast<int>(bounds[0]+bounds[2]*0.5F);
        const auto y=static_cast<int>(bounds[1]+bounds[3]*0.5F);
        if(!ui.wantsPointer(x,y))
            throw std::runtime_error(std::string("Room UI control cannot receive pointer input: ")+id);
        emittedActions.clear();
        ui.pointer(x,y,true);
        ui.pointer(x,y,false);
        if(std::string_view(id).find("timer-sound-")==0)
            std::cout<<"Room sound input "<<id<<" bounds="<<nlohmann::json(bounds).dump()
                     <<" pointer="<<x<<","<<y<<" actions="<<nlohmann::json(emittedActions).dump()<<'\n';
        if(std::string_view(id)!="timer-sound-start-volume"
            && std::find(emittedActions.begin(),emittedActions.end(),action?action:id)==emittedActions.end())
            throw std::runtime_error(std::string("Room UI input did not activate: ")+id);
        tick();
    };
    tick();
    const auto beforeCommit=ui.bounds("timer-sound-toggle");
    tick();
    const auto afterCommit=ui.bounds("timer-sound-toggle");
    std::cout<<"Room sound layout viewport=1280x720 density=1 toggleBefore="
             <<nlohmann::json(beforeCommit).dump()<<" toggleAfter="<<nlohmann::json(afterCommit).dump()<<'\n';
    click("timer-stats");
    check(labels.count("work-today") && labels.count("calendar-month") && labels.count("calendar-selected-date"));
    click("timer-stats");
    click("room-cup-shop-toggle");
    check(ui.text("room-cup-balance")=="10000 points");
    const auto grant=nlohmann::json::parse("[1,10000]");
    check(save->read("room-first-points")==grant);
    check(cupVisible(runtime,"room-cup-default") && !cupVisible(runtime,"room-cup-purchased"));
    click("room-cup-offer");
    click("room-cup-cancel");
    check(save->read("room-purchases").is_null());
    const auto blockedLayout=nlohmann::json::parse(R"([2,"future layout"])");
    save->write("room-cup-layout",blockedLayout);
    click("room-cup-offer");
    click("room-cup-confirm");
    const auto purchase=nlohmann::json::parse(R"([1,[["Cup_2A",3000]]])");
    check(save->read("room-purchases")==purchase && ui.text("room-cup-balance")=="7000 points");
    check(save->read("room-cup-layout")==blockedLayout);
    check(cupVisible(runtime,"room-cup-default") && !cupVisible(runtime,"room-cup-purchased"));
    save->write("room-cup-layout",nlohmann::json::parse(R"([1,"MugCup_1"])"));
    click("room-cup-offer");
    const auto equipped=nlohmann::json::parse(R"([1,"Cup_2A"])");
    check(save->read("room-cup-layout")==equipped && save->read("room-purchases")==purchase);
    check(!cupVisible(runtime,"room-cup-default") && cupVisible(runtime,"room-cup-purchased"));
    check(save->read("work-calendar")==oldWork);
    click("timer-toggle-button","timer-toggle");
    for(int step=0;step<120;++step)game.advance(0.25);
    click("timer-toggle-button","timer-toggle");
    for(int step=0;step<4;++step)game.advance(0.25);
    click("timer-toggle-button","timer-toggle");
    for(int step=0;step<120;++step)game.advance(0.25);
    check(ui.text("room-cup-balance")=="7000 points");
    click("timer-end-button","timer-reset");
    for(int frame=0;frame<16;++frame)tick();
    if(ui.text("room-cup-balance")!="7010 points")
        throw std::runtime_error("Room cup balance did not include ten earned points: "+ui.text("room-cup-balance"));
    const auto settledWork=save->read("work-calendar");
    check(settledWork.at(0)==2 && settledWork.at(2).at(0)==2
        && settledWork.at(2).at(2)==10 && settledWork.at(3)==0);
    check(std::abs(settledWork.at(2).at(1).get<double>()-9.0)<1e-6);
    check(settledWork.at(1).front()==oldWork.at(1).front());
    double totalWork=0;
    for(const auto& year:settledWork.at(1))
        for(const auto& day:year.at(1))totalWork+=day.at(1).get<double>();
    check(std::abs(totalWork-102.0)<1e-6);
    check(game.input().activate("timer-reset"));
    tick();
    check(save->read("work-calendar")==settledWork && ui.text("room-cup-balance")=="7010 points");
    click("room-cup-shop-toggle");
    if(labels.count("timer-sound-toggle")!=1)
        throw std::runtime_error("Room timer did not initialize its sound menu");
    click("timer-sound-toggle");
    click("timer-sound-start-volume");
    if(!ui.wantsKeyboard())throw std::runtime_error("Timer sound volume did not receive focus");
    ui.setFormValue("timer-sound-start-volume","37");
    click("timer-sound-start-2");
    click("timer-sound-countup");
    click("timer-sound-finish-mute");
    if(ui.text("timer-sound-finish-mute")!="Muted")throw std::runtime_error("Count-up mute was not displayed");
    const auto soundSettings=nlohmann::json::parse("[1,[2,37,0,1,50,0],[1,50,0,1,50,1]]");
    ProjectSaveStore soundReopen(root/"profile",project.id);
    const auto savedSoundSettings=soundReopen.read("timer-sound-settings");
    if(savedSoundSettings!=soundSettings)
        throw std::runtime_error("Unexpected persisted timer sound settings: "+savedSoundSettings.dump());
    const auto futureSettings=nlohmann::json::parse("[2,[\"future preferences\"]]");
    soundReopen.write("timer-sound-settings",futureSettings);
    click("timer-sound-finish-mute");
    if(soundReopen.read("timer-sound-settings")!=futureSettings)throw std::runtime_error("Newer timer sound settings were overwritten");
    if(ui.text("timer-sound-status")!="Could not apply sound setting")
        throw std::runtime_error("Timer sound write failure was not displayed");
    click("timer-sound-toggle");
    click("opening-story-start");
    for(int frame=0;frame<90;++frame)tick();
    check(ui.text("opening-story-option-label-2")=="Walk down to the pier");
    check(save->read("room-unlocks").is_null());
    click("opening-story-option-2");
    for(int frame=0;frame<90;++frame)tick();
    check(ui.text("opening-story-line")=="At the pier, a small lamp marks the way home.");
    check(save->read("room-unlocks").at(1)==nlohmann::json::array({"harbor-lights"}));
    ProjectSaveStore reopened(root/"profile",project.id);
    check(reopened.read("room-unlocks")==save->read("room-unlocks"));
    click("opening-story-log");
    click("opening-story-replay-1");
    check(ui.text("opening-story-line")!="At the pier, a small lamp marks the way home.");
    scripts->shutdown();

    RuntimeLifecycle cold;
    cold.start();
    LevelSession coldLevels(project,cold);
    GameRuntime coldGame(cold,application::systems(),application::configuration(project));
    std::map<std::string,std::string> coldLabels;
    auto coldScripts=application::scripts(project,cold,coldGame,coldLevels.assets());
    coldScripts->setLevelSession(coldLevels);
    auto coldSave=std::make_shared<ProjectSaveStore>(root/"profile",project.id);
    coldScripts->setSaveStore(coldSave);
    coldScripts->setUiProvider([]{return static_cast<GameUi*>(nullptr);});
    coldScripts->setUiHandler([&](std::string id,std::string text){
        coldLabels.insert_or_assign(std::move(id),std::move(text));
    });
    enterRoom(coldLevels);
    coldGame.setBeforeStep([&](double delta){coldScripts->fixedStep(delta);});
    coldGame.advance(1.0/60.0);
    coldGame.advance(1.0/60.0);
    check(coldGame.input().activate("room-cup-shop-toggle"));
    coldGame.advance(1.0/60.0);
    if(!coldScripts->errors().empty())throw std::runtime_error(coldScripts->errors().front());
    check(!cupVisible(cold,"room-cup-default") && cupVisible(cold,"room-cup-purchased"));
    check(coldSave->read("room-first-points")==grant && coldSave->read("room-purchases")==purchase
        && coldSave->read("room-cup-layout")==equipped);
    check(coldSave->read("work-calendar")==settledWork && coldLabels.at("room-cup-balance")=="7010 points");
    std::cout<<"Room cup first grant, purchase, failed equip, retry and cold selection passed\n";
    std::cout<<"Room work calendar v1 migration and 7000 to 7010 balance passed on live and cold room\n";
}
int main(int argc,char** argv){auto root=std::filesystem::temp_directory_path()/("azure_script_tests_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 try {
  Project::create(root,"Scripts");auto project=Project::load(root/"project.azureproject");
  checkScriptLevelControl(project);
  checkPlayerExit(project);
  checkLayeredCommands(project);
  checkScriptLibraries(project);
  checkDataLibraries(project);
  checkModularTables(project);
  checkWatch(project);
  if(argc==2)checkRoomGameplay(std::filesystem::u8path(argv[1]),root/"staged-room");
  write(root/"assets/good.lua",R"(function update(dt) self:set('azure.transform','translation',{3,4,5}) end
function trigger(other, entered) if entered then self:load_level('assets:/startup.azscene') end end)");
  write(root/"assets/bad.lua","function update(dt) error('isolated error') end");
  write(root/"assets/loop.lua","function update(dt) while true do end end");
  AssetDatabase assets(project);assets.refresh();RuntimeLifecycle runtime;SceneDocument scene;
  for(const char* name:{"good","bad","loop"}) {SceneNode node;node.id=name;scene.nodes.push_back(node);}
  runtime.loadScene(scene);runtime.start();GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
  for(const char* name:{"good","bad","loop"})runtime.world().addComponent(runtime.entity(name),game::Script{"assets:/"+std::string(name)+".lua",true});
  ScriptRuntime scripts(runtime,game,assets);std::string requested;scripts.setLevelHandler([&](std::string path){requested=path;});
  scripts.update(1.0/60.0);check(scripts.activeCount()==1 && scripts.errors().size()==2);
  auto good=runtime.entity("good");check(runtime.world().tryGet<ecs::TransformComponent>(good)->translation[0]==3);
  scripts.dispatch({good,runtime.entity("bad"),true});check(requested=="assets:/startup.azscene");
  write(root/"assets/good.lua","function update(");scripts.reloadChanged();scripts.update(1.0/60.0);
  check(scripts.activeCount()==1 && runtime.world().tryGet<ecs::TransformComponent>(good)->translation[1]==4);
  write(root/"assets/good.lua","function update(dt) self:set('azure.transform','translation',{7,8,9}) end");scripts.reloadChanged();scripts.update(1.0/60.0);
  check(runtime.world().tryGet<ecs::TransformComponent>(good)->translation[2]==9);
  write(root/"assets/good.lua",R"(function init() self:set('azure.transform','translation',{100,100,100});self:load_level('bad');error('init failed') end)");
  scripts.reloadChanged();scripts.update(1.0/60.0);
  check(scripts.activeCount()==1 && runtime.world().tryGet<ecs::TransformComponent>(good)->translation[0]==7 && requested=="assets:/startup.azscene");
  write(root/"assets/good.lua","self:set('azure.transform','translation',{100,100,100})");scripts.reloadChanged();scripts.update(1.0/60.0);
  check(runtime.world().tryGet<ecs::TransformComponent>(good)->translation[0]==7);
  write(root/"assets/good.lua",R"(function update(dt) self:destroy() end)");scripts.reloadChanged();scripts.update(1.0/60.0);runtime.beginFrame(1.0/60.0);scripts.update(1.0/60.0);
  check(!runtime.world().valid(good) && scripts.activeCount()==0);
  SceneDocument lifetime;SceneNode owner;owner.id="owner";lifetime.nodes.push_back(owner);
  runtime.replaceScene(lifetime);auto ownerEntity=runtime.entity("owner");
  runtime.world().addComponent(ownerEntity,game::Script{"assets:/good.lua",true});
  write(root/"assets/good.lua",R"(function update(dt) self:destroy() end
function shutdown() self:set('azure.transform','translation',{11,12,13}) end)");
  {ScriptRuntime scoped(runtime,game,assets);scoped.update(1.0/60.0);}
  check(runtime.world().tryGet<ecs::TransformComponent>(ownerEntity)->translation[0]==11);
  runtime.beginFrame(1.0/60.0);check(!runtime.world().valid(ownerEntity));
  // A queued handle must not delete a same-ID entity in a replacement World.
  runtime.replaceScene(lifetime);ownerEntity=runtime.entity("owner");
  runtime.world().addComponent(ownerEntity,game::Script{"assets:/good.lua",true});
  {ScriptRuntime scoped(runtime,game,assets);scoped.update(1.0/60.0);}
  runtime.replaceScene(lifetime);runtime.beginFrame(1.0/60.0);check(runtime.world().valid(runtime.entity("owner")));
  ownerEntity=runtime.entity("owner");runtime.world().addComponent(ownerEntity,game::Script{"assets:/good.lua",true});
  write(root/"assets/good.lua","function trigger(other, entered) self:get('azure.transform','translation') end");
  {ScriptRuntime stale(runtime,game,assets);stale.update(1.0/60.0);
   runtime.world().destroyEntity(ownerEntity);stale.dispatch({ownerEntity,ecs::kInvalidEntity,true});
   check(stale.activeCount()==0 && stale.errors().back().find("handle is stale")!=std::string::npos);}
  auto level=nlohmann::json::parse(R"({"schemaVersion":1,"id":"hot","resources":[],"nodes":[{"id":"hero","components":{"azure.script":{"type":"azure.script","version":1,"data":{"asset":"assets:/good.lua"}}}}]})");
  write(root/"assets/hot.azurelevel",level.dump());project.startupScene="assets:/hot.azurelevel";
  write(root/"assets/good.lua","function update(dt) self:set('azure.transform','translation',{1,2,3}) end");
  RuntimeLifecycle hot;hot.start();LevelSession session(project,hot);GameRuntime hotGame(hot,application::systems(),application::legacyConfiguration());
  ScriptRuntime hotScripts(hot,hotGame,session.assets());hotScripts.update(1.0/60.0);
  auto hero=hot.entity("hero");const auto revision=hot.sceneRevision();
  write(root/"assets/good.lua","function update(dt) self:set('azure.transform','translation',{4,5,6}) end");
  std::this_thread::sleep_for(std::chrono::milliseconds(550));
  check(!session.poll() && hot.sceneRevision()==revision && hot.entity("hero")==hero);
  hotScripts.reloadChanged();hotScripts.update(1.0/60.0);
  check(hot.world().tryGet<ecs::TransformComponent>(hero)->translation[2]==6);
  write(root/"assets/good.lua","function init() self.id='forged' end");
  hotScripts.reloadChanged();hotScripts.update(1.0/60.0);
  check(!hotScripts.errors().empty() && hotScripts.errors().back().find("read only")!=std::string::npos);
  check(hotScripts.activeCount()==1 && hot.world().tryGet<ecs::TransformComponent>(hero)->translation[2]==6);
  write(root/"assets/good.lua",R"(function init() self.counter=0 end
function update(dt) self.counter=self.counter+1;self:set('azure.transform','translation',{self.counter,0,0}) end)");
  hotScripts.reloadChanged();hotScripts.update(1.0/60.0);hotScripts.update(1.0/60.0);
  check(hotScripts.activeCount()==1 && hot.world().tryGet<ecs::TransformComponent>(hero)->translation[0]==2);
  write(root/"assets/good.lua",R"(function update(dt) self:set('azure.transform','translation',{7,0,0}) end
function shutdown() self:set('azure.transform','translation',{11,0,0});self:spawn('reserved','',{0,0,0}) end)");
  hotScripts.reloadChanged();hotScripts.update(1.0/60.0);
  write(root/"assets/good.lua",R"(function init() self:set('azure.transform','translation',{999,0,0});self:spawn('reserved','',{0,0,0}) end)");
  hotScripts.reloadChanged();
  check(hotScripts.activeCount()==1 && hot.world().tryGet<ecs::TransformComponent>(hero)->translation[0]==999);
  hot.beginFrame(0);check(hot.entity("reserved")!=ecs::kInvalidEntity);
#ifdef _WIN32
  // Transient entity lookups must be collectible independently of the scene.
  write(root/"assets/lookup.lua",R"(function init() self.counter=0 end
function update(dt)
 for i=1,64 do local other=self:find('owner');assert(other:alive()) end
 self.counter=self.counter+1
 self:set('azure.transform','translation',{self.counter,0,0})
end)");
  assets.refresh();RuntimeLifecycle lookupWorld;SceneDocument lookupScene;SceneNode lookupOwner;lookupOwner.id="owner";lookupScene.nodes.push_back(lookupOwner);
  lookupWorld.loadScene(lookupScene);lookupWorld.start();GameRuntime lookupGame(lookupWorld,application::systems(),application::legacyConfiguration());
  lookupWorld.world().addComponent(lookupWorld.entity("owner"),game::Script{"assets:/lookup.lua",true});
  ScriptRuntime lookup(lookupWorld,lookupGame,assets);
  for(int frame=0;frame<100;++frame)lookup.update(1.0/60.0);
  const auto beforeLookups=privateMemoryBytes();
  for(int frame=0;frame<400;++frame)lookup.update(1.0/60.0);
  const auto afterLookups=privateMemoryBytes();
  check(lookup.errors().empty() && lookup.activeCount()==1);
  check(lookupWorld.world().tryGet<ecs::TransformComponent>(lookupWorld.entity("owner"))->translation[0]==500);
  std::cout<<"Lua lookup private bytes: "<<beforeLookups<<" -> "<<afterLookups<<'\n';
  if(afterLookups>beforeLookups+8*1024*1024)throw std::runtime_error("Transient Lua find proxies retained more than eight MiB");
#endif
  std::cout<<"Lua reflection, error and loop isolation, triggers, reload retention and entity cleanup passed\n";
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';std::filesystem::remove_all(root);return 1;}
 std::filesystem::remove_all(root);
}

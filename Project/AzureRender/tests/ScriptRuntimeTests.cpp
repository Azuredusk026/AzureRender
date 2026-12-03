#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/ScriptRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include <algorithm>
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
  GameRuntime game(runtime,application::systems(),application::explorationConfiguration());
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
    write(assets/"test-legacy.lua",R"(function update(dt) assert(base==nil and value==nil) end)");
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
void checkRoomCalendar(const std::filesystem::path& source,const std::filesystem::path& root) {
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
    auto scripts=application::scripts(project,runtime,game,levels.assets());
    scripts->setLevelSession(levels);
    scripts->setSaveStore(std::make_shared<ProjectSaveStore>(root/"profile",project.id));
    scripts->setUiProvider([]{return static_cast<GameUi*>(nullptr);});
    scripts->setUiHandler([&](std::string id,std::string text){labels.insert_or_assign(std::move(id),std::move(text));});
    levels.request("assets:/room.azurelevel");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(levels.revision()==1 && levels.lastError().empty() && std::chrono::steady_clock::now()<deadline){
        levels.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(levels.revision()==2 && levels.current().scene.sceneId=="room" && levels.lastError().empty());
    scripts->fixedStep(1.0/60.0);
    check(game.input().activate("timer-stats"));
    scripts->fixedStep(1.0/60.0);
    game.input().endStep();
    if(!scripts->errors().empty())throw std::runtime_error(scripts->errors().front());
    check(labels.count("work-today") && labels.count("calendar-month") && labels.count("calendar-selected-date"));
    scripts->shutdown();
}
int main(int argc,char** argv){auto root=std::filesystem::temp_directory_path()/("azure_script_tests_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 try {
  Project::create(root,"Scripts");auto project=Project::load(root/"project.azureproject");
  checkScriptLevelControl(project);
  checkScriptLibraries(project);
  if(argc==2)checkRoomCalendar(std::filesystem::u8path(argv[1]),root/"staged-room");
  write(root/"assets/good.lua",R"(function update(dt) self:set('azure.transform','translation',{3,4,5}) end
function trigger(other, entered) if entered then self:load_level('assets:/startup.azscene') end end)");
  write(root/"assets/bad.lua","function update(dt) error('isolated error') end");
  write(root/"assets/loop.lua","function update(dt) while true do end end");
  AssetDatabase assets(project);assets.refresh();RuntimeLifecycle runtime;SceneDocument scene;
  for(const char* name:{"good","bad","loop"}) {SceneNode node;node.id=name;scene.nodes.push_back(node);}
  runtime.loadScene(scene);runtime.start();GameRuntime game(runtime,application::systems(),application::explorationConfiguration());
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
  RuntimeLifecycle hot;hot.start();LevelSession session(project,hot);GameRuntime hotGame(hot,application::systems(),application::explorationConfiguration());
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
  lookupWorld.loadScene(lookupScene);lookupWorld.start();GameRuntime lookupGame(lookupWorld,application::systems(),application::explorationConfiguration());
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

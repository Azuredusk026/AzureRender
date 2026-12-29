#include "ExplorationComponents.hpp"
#include "runtime/GameRuntime.hpp"
#include "render/features/ocean/OceanSurfaceSampler.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/GameInputReplay.hpp"
#include "runtime/ScriptRuntime.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "scene/TransformEditing.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
using namespace azurerender;
void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
template<class F> void rejects(F&& function) { bool failed=false;try { function(); } catch(const std::exception&) { failed=true; } check(failed,"Invalid input must be rejected"); }
struct CountingSystem final:IRuntimeSystem {
    std::vector<std::string>& log;std::string id;bool fail;
    CountingSystem(std::vector<std::string>& trace,std::string name,bool failure):log(trace),id(std::move(name)),fail(failure) {}
    void initialize(RuntimeSystemContext&) override { log.push_back("start:"+id);if(fail)throw std::runtime_error("Initialization failure"); }
    void sceneChanged(RuntimeSystemContext&) override { log.push_back("scene:"+id); }
    void fixedStep(RuntimeSystemContext& c) override { check(c.fixedStep==1.0/60,"Fixed step must be 60 Hz");log.push_back("step:"+id); }
    void shutdown(RuntimeSystemContext&) noexcept override { log.push_back("stop:"+id); }
};
void composition() {
    using Json=nlohmann::json;
    RuntimeLifecycle runtime;runtime.start();std::vector<std::string> trace;
    SystemRegistry registry;
    registry.add("counter",[&](const Json& config) { return std::make_unique<CountingSystem>(trace,config.at("label").get<std::string>(),false); });
    registry.add("failure",[&](const Json&) { return std::make_unique<CountingSystem>(trace,"failure",true); });
    rejects([&] { registry.add("counter",[](const Json&) { return std::unique_ptr<IRuntimeSystem>{}; }); });
    rejects([&] { registry.create("missing",Json::object()); });
    registry.add("null",[](const Json&) { return std::unique_ptr<IRuntimeSystem>{}; });
    rejects([&] { registry.create("null",Json::object()); });
    Json config={{"schemaVersion",1},{"input",Json::object()},{"systems",Json::array({{{"id","counter"},{"config",{{"label","one"}}}}})}};
    { GameRuntime game(runtime,registry,config);game.advance(1.0/30);runtime.pause();game.advance(.1);runtime.step();game.advance(.1);runtime.resume();
      check(game.steps()==3,"Registered system must obey pause and single-step");
      SceneDocument replacement;runtime.replaceScene(replacement);game.advance(1.0/60);
      check(game.steps()==4,"Registered system must survive scene replacement"); }
    check(trace==std::vector<std::string>{"start:one","scene:one","step:one","step:one","step:one","scene:one","step:one","stop:one"},"Lifecycle and scene callbacks must execute in declared order");
    trace.clear();config["systems"].push_back({{"id","failure"}});
    rejects([&] { GameRuntime game(runtime,registry,config); });
    check(trace==std::vector<std::string>{"start:one","start:failure","stop:failure","stop:one"},"Initialization failure must close in reverse order");
    for(const auto& invalid:std::vector<Json>{Json{{"schemaVersion",2}},Json{{"schemaVersion",1},{"input",Json::object()},{"systems",Json::object()}},Json{{"schemaVersion",1},{"input",Json::object()},{"systems",{{{"id","missing"}}}}}})
        rejects([&] { GameRuntime game(runtime,registry,invalid); });
    GameRuntime bare(runtime);bare.input().key(87,true);bare.advance(1.0/60);
    check(!bare.input().down("move-forward")&&!bare.hasCamera(),"Core scheduling must not install application defaults");
    trace.clear();config["systems"].erase(1);
    { GameRuntime game(runtime,registry,config);game.advance(1.0/60);
      runtime.defer([&](auto&) { SceneDocument next;runtime.replaceScene(next); });game.advance(1.0/60);
      check(trace==std::vector<std::string>{"start:one","scene:one","step:one","scene:one"},"Deferred scene change must notify systems and preserve frame cancellation");
      game.advance(1.0/60);
      check(trace==std::vector<std::string>{"start:one","scene:one","step:one","scene:one","step:one"},"The following frame must step the notified new world"); }
    auto invalidVersion=config;invalidVersion["schemaVersion"]=1.5;
    rejects([&] { GameRuntime game(runtime,registry,invalidVersion); });
}
void projectSelection() {
    RuntimeLifecycle runtime;
    SceneDocument scene;
    SceneNode node;
    node.id = "objective";
    scene.nodes.push_back(node);
    runtime.loadScene(scene);
    runtime.start();
    Project project;
    {
        auto legacy = application::createGame(runtime, project);
        check(legacy->input().hasAction("interact") && legacy->input().bound(87),
              "Version-one projects without a runtime must retain their input profile");
    }
    project.runtimeConfiguration = {
        {"schemaVersion", 1}, {"input", nlohmann::json::object()}, {"systems", nlohmann::json::array()}};
    auto neutral = application::createGame(runtime, project);
    neutral->advance(1.0 / 60.0);
    check(neutral->input().keys().empty() && !neutral->hasCamera() && neutral->steps() == 1,
          "An explicitly empty project must advance without gameplay controls");
    auto& world = runtime.world();
    const auto entity = runtime.entity("objective");
    world.addComponent(entity, exploration::TaskState{});
    world.addComponent(entity, exploration::Collectible{});
    world.addComponent(entity, exploration::Door{});
    world.addComponent(entity, exploration::Checkpoint{});
    auto report = nlohmann::json{{"frame", 42}};
    application::appendProjectObservations(runtime, report);
    check(report.at("frame") == 42 && report.at("collectibles") == 1 &&
          report.at("tasks").at(0).at("node") == "objective" && !report.at("doorOpen").get<bool>(),
          "Project telemetry must preserve existing host fields and task identities");
    world.tryGet<exploration::Collectible>(entity)->collected = true;
    world.tryGet<exploration::Door>(entity)->open = true;
    world.tryGet<exploration::Checkpoint>(entity)->activated = true;
    application::appendProjectObservations(runtime, report);
    check(report.at("collectibles") == 0 && report.at("tasks").size() == 1 &&
          report.at("doorOpen").get<bool>() && report.at("checkpointActivated").get<bool>(),
          "Project telemetry must replace the previous frame without installing a gameplay system");
}

void configuration() {
    using Json=nlohmann::json;
    InputActions input;input.configure({{"navigate",{262,263}},{"sprint",{340,344}}});
    input.key(262,true);check(input.down("navigate"),"Configured arrow input must work");
    rejects([&] { input.configure({{"bad",{999}}}); });check(input.down("navigate"),"Invalid rebinding must preserve existing state");
    input.configure({{"navigate",{265}}});check(!input.down("navigate")&&!input.bound(262),"Rebinding must release and replace held keys");
    input.key(265,true);input.setFocused(false);input.setFocused(true);check(!input.down("navigate"),"Focus loss must release rebound controls");
    auto config=application::legacyConfiguration();auto registry=application::systems();
    RuntimeLifecycle runtime;SceneDocument scene;SceneNode ground;ground.id="floor";ground.translation={0,-1,0};scene.nodes.push_back(ground);
    SceneNode hero;hero.id="pilot";hero.translation={0,1,0};scene.nodes.push_back(hero);runtime.loadScene(scene);runtime.start();
    game::RigidBody floor;floor.halfExtent={50,1,50};runtime.world().addComponent(runtime.entity("floor"),floor);
    game::Character character;character.inputProfile="pilot";character.speed=2;runtime.world().addComponent(runtime.entity("pilot"),character);
    game::Animator animator;animator.locomotion=true;animator.locomotionProfile="motion";runtime.world().addComponent(runtime.entity("pilot"),animator);
    config["input"]={{"west",{263}},{"east",{262}},{"north",{265}},{"south",{264}},{"leap",{32}},{"boost",{340,344}},{"use",{70}}};
    config["systems"][0]["config"]["profiles"]={{"pilot",{{"left","west"},{"right","east"},{"forward","north"},{"back","south"},{"jump","leap"},{"sprint","boost"}}}};
    config["systems"][2]["config"]["profiles"]={{"motion",{{"idle","stationary"},{"moving","advance"},{"threshold",.1}}}};
    config["systems"][5]["config"]["action"]="use";
    GameRuntime game(runtime,registry,config);
    for(int i=0;i<60;++i)game.advance(1.0/60);
    auto* driven=runtime.world().tryGet<game::Animator>(runtime.entity("pilot"));
    check(driven->state=="stationary","Locomotion must use the configured idle state");
    auto replay=GameInputReplay::parse({{"schemaVersion",1},{"actions",Json::array({{{"frame",0},{"action","key"},{"key",265},{"down",true}}})}});
    replay.apply(0,game);game.input().key(344,true);
    for(int i=0;i<60;++i)game.advance(1.0/60);
    check(driven->state=="advance"&&std::abs(driven->playbackRate-2.5F)<.05F,"Custom actions and state names must drive sprint animation");
    auto bad=config;bad["systems"][0]["config"]["profiles"]["pilot"]["forward"]="unbound";
    bool unboundRejected=false;try { GameRuntime invalid(runtime,registry,bad); } catch(const std::exception&) { unboundRejected=true; }
    check(unboundRejected,"Unbound movement action must fail during assembly");
}
void transitionInput() {
    using Json=nlohmann::json;
    auto project=Project::load(std::filesystem::path(AZURE_INSPECTOR_PROJECT)/"project.azureproject");
    RuntimeLifecycle runtime;LevelSession levels(project,runtime);runtime.start();
    GameRuntime game(runtime);game.input().configure({{"move",{87}}});
    const auto makeReplay=[&](unsigned timeout) {return GameInputReplay::parse({{"schemaVersion",1},{"actions",Json::array({
        {{"frame",2},{"action","wait-level"},{"reference",project.startupScene},{"afterRevision",levels.revision()},{"timeoutFrames",timeout}},
        {{"frame",3},{"action","key"},{"key",87},{"down",true}},
        {{"frame",5},{"action","key"},{"key",87},{"down",false}}
    })}});};
    auto replay=makeReplay(100);
    replay.apply(2,game,&levels);replay.apply(70,game,&levels);
    check(replay.consumed()==0&&!game.input().down("move"),"Pending transition must retain all route input");
    levels.request(project.startupScene);check(levels.poll(),"Same-level restart must commit through its session");
    replay.apply(71,game,&levels);
    check(replay.consumed()==1&&!game.input().down("move"),"Transition barrier must preserve relative input spacing");
    replay.apply(72,game,&levels);check(game.input().down("move"),"Delayed route must begin after commit");
    replay.apply(74,game,&levels);check(!game.input().down("move")&&replay.consumed()==3,"Delayed key release must retain its duration");
    auto timeout=makeReplay(10);timeout.apply(2,game,&levels);
    rejects([&]{timeout.apply(12,game,&levels);});check(timeout.consumed()==0,"Expired wait must fail without consuming route input");
    auto missing=makeReplay(10);rejects([&]{missing.apply(2,game);});
    check(missing.consumed()==0,"Missing session must preserve the pending barrier");
    for(const Json value:Json::array({0,-1,1.5,1000001})) {
        rejects([&]{GameInputReplay::parse({{"schemaVersion",1},{"actions",Json::array({
            {{"frame",0},{"action","wait-level"},{"reference",project.startupScene},{"timeoutFrames",value}}
        })}});});
    }
}
void dynamicInput() {
    using Json=nlohmann::json;
    RuntimeLifecycle runtime;runtime.start();auto registry=application::systems();
    GameRuntime game(runtime,registry,application::legacyConfiguration());
    auto replay=GameInputReplay::parse({{"schemaVersion",1},{"actions",Json::array({{{"frame",10},{"action","key"},{"key",87},{"down",false}}})}});
    replay.enqueue({{"action","focus"},{"focused",true}},0);
    replay.enqueue({{"action","key"},{"key",87},{"down",true}},1);
    replay.apply(1,game);
    check(game.input().down("move-forward")&&replay.consumed()==2,"Dynamic events must precede future script actions");
    replay.apply(10,game);
    check(!game.input().down("move-forward")&&replay.consumed()==3,"Script releases must survive queue insertion");
    rejects([&]{replay.enqueue({{"action","key"},{"key",999},{"down",true}},11);});
    rejects([&]{replay.enqueue({{"action","key"},{"key",87},{"down",1}},11);});
    for(unsigned i=0;i<9000;++i){replay.enqueue({{"action","focus"},{"focused",true}},11+i);replay.apply(11+i,game);}
    check(replay.consumed()==9003,"Queue compaction must preserve cumulative consumption");
    for(unsigned i=0;i<8192;++i)replay.enqueue({{"action","focus"},{"focused",true}},20000);
    rejects([&]{replay.enqueue({{"action","focus"},{"focused",true}},20000);});
    rejects([&]{GameInputReplay::parse({{"schemaVersion",1.0},{"actions",Json::array()}});});
}
void oceanBuoyancy() {
    auto project=Project::load(std::filesystem::path(AZURE_OCEAN_PROJECT)/"project.azureproject");
    RuntimeLifecycle runtime;LevelSession level(project,runtime);runtime.start();
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    auto* settings=runtime.world().tryGet<OceanSurfaceComponent>(runtime.entity("ocean"));
    const auto* pose=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("navigation-buoy"));
    check(settings&&pose,"Missing buoy or authored ocean component");
    ocean::OceanSurfaceSampler sampler;
    sampler.configure(*settings);
    float low=100,high=-100,pitch=0,roll=0,lag=0,maxHeaveStep=0;
    auto previous=*pose;
    for(unsigned i=1;i<=3600;++i){
        game.advance(1./60.);
        const float expectedHeight=sampler.sampleHeight(settings->waterLevelMeters,pose->translation[0],pose->translation[2],i/60.F);
        const float offset=pose->translation[1]+.20F-expectedHeight;
        check(std::isfinite(offset)&&std::abs(offset)<.65F,"Floating body lost its waterline");
        const float heaveStep=std::abs(pose->translation[1]-previous.translation[1]);
        maxHeaveStep=std::max(maxHeaveStep,heaveStep);
        check(heaveStep<.10F,"Heave snapped between fixed steps");
        check(std::hypot(pose->rotation[0]-previous.rotation[0],pose->rotation[2]-previous.rotation[2])<1.F,
              "Floating body tilted abruptly");
        lag=std::max(lag,std::abs(offset));
        pitch=std::max(pitch,std::abs(pose->rotation[0]));
        roll=std::max(roll,std::abs(pose->rotation[2]));
        low=std::min(low,pose->translation[1]);high=std::max(high,pose->translation[1]);
        previous=*pose;
    }
    check(high-low>.1F&&pitch>.1F&&roll>.1F&&lag>.025F,"Buoy failed to heave, tilt or lag the waves");
    check(std::max(pitch,roll)>=4.F&&std::max(pitch,roll)<=8.5F,"Buoy rock angle missed the 4-8 degree target");
    settings->swellStrength=0;
    settings->windSpeedMetersPerSecond=0;
    settings->waterLevelMeters=.7F;
    for(int i=0;i<300;++i)game.advance(1./60.);
    check(std::abs(pose->translation[1]-.5F)<.001F &&
          std::hypot(pose->rotation[0],pose->rotation[2])<.01F,"Flat water did not settle at the default draft");

    using Json=nlohmann::json;
    auto registry=application::systems();
    Json body={{"node","navigation-buoy"},{"radiusMeters",1.5},{"draftMeters",.35},
               {"stiffness",25.},{"linearDamping",8.},{"angularStiffness",15.},{"angularDamping",7.},
               {"samplePoints",{{0.,0.},{-1.2,0.},{1.2,0.},{0.,-2.},{0.,2.}}}};
    const Json config={{"surface","ocean"},{"bodies",Json::array({body})}};
    auto configured=registry.create("ocean-buoyancy",config);
    RuntimeSystemContext context{runtime,game.input(),game.physics(),game,1.0/60.0};
    for(int i=0;i<300;++i)configured->fixedStep(context);
    check(std::abs(pose->translation[1]-.35F)<.001F,"Authored hull did not settle at its draft");
    auto invalid=config;
    invalid["bodies"][0]["samplePoints"]={{0.,0.},{1.,0.},{2.,0.},{3.,0.},{4.,0.}};
    rejects([&]{registry.create("ocean-buoyancy",invalid);});
    invalid=config;
    invalid["bodies"][0]["stiffness"]=-1;
    rejects([&]{registry.create("ocean-buoyancy",invalid);});
    invalid=config;
    invalid["bodies"][0]["angularStiffness"]=0;
    rejects([&]{registry.create("ocean-buoyancy",invalid);});
    invalid=config;
    invalid["bodies"][0]["slopeResponse"]=0;
    rejects([&]{registry.create("ocean-buoyancy",invalid);});
    std::cout<<"Buoy heave "<<high-low<<" m, pitch "<<pitch<<", roll "<<roll
             <<" degrees, max heave step "<<maxHeaveStep<<" m, max wave offset "<<lag<<" m over 3600 fixed steps\n";
}
void tetherRope() {
    using Json=nlohmann::json;
    const Json line={{"start",{{"node","socket"},{"offset",{-.5,0,0}}}},{"end",{{"node","strand-tip"}}},
                     {"lengthMeters",5.},{"links",{"a","b","c","d","e"}}};
    const Json config={{"lines",Json::array({line})}};
    auto registry=application::systems();
    for(const auto& invalid:Json::array({
            Json{{"lengthMeters",0}},Json{{"lengthMeters",true}},Json{{"takeUpMeters",6}},
            Json{{"bend",{0,0,0}}},Json{{"bend",{0,1}}},Json{{"rollDegrees",361}},
            Json{{"start",{{"node","socket"},{"offset",{1,2,3,4}}}}},Json{{"links",{"a","a"}}},
            Json{{"dynamics",{{"acceleration",0},{"dampingPerSecond",2}}}},
            Json{{"dynamics",{{"acceleration",10},{"dampingPerSecond",-1}}}},
            Json{{"dynamics",{{"acceleration",10},{"dampingPerSecond",2},{"extra",1}}}},
            Json{{"dynamics",{{"acceleration",10},{"dampingPerSecond",2}}},{"links",{"a"}}},
            Json{{"links",{"socket"}}},Json{{"unexpected",42}}})) {
        auto bad=config;
        bad["lines"][0].update(invalid);
        rejects([&]{registry.create("tether",bad);});
    }
    auto duplicate=config;
    duplicate["lines"].push_back(line);
    rejects([&]{registry.create("tether",duplicate);});
    SceneDocument fixture;
    for(const auto id:{"carrier","socket","strand-tip","a","b","c","d","e"}) {
        SceneNode node;node.id=id;fixture.nodes.push_back(node);
    }
    fixture.nodes[0].translation={-2,0,-2};
    fixture.nodes[0].rotation={0,90,0};
    fixture.nodes[0].scale={2,1,1};
    fixture.nodes[1].parentId="carrier";
    fixture.nodes[1].translation={-.5F,0,0};
    fixture.nodes[2].translation={2,0,0};
    RuntimeLifecycle runtime;runtime.loadScene(fixture);runtime.start();
    auto setup=Project::emptyRuntimeConfiguration();
    setup["systems"].push_back({{"id","tether"},{"config",config}});
    GameRuntime game(runtime,registry,setup);
    auto pose=[&](const char* id)->ecs::TransformComponent& {
        auto* transform=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity(id));
        check(transform!=nullptr,"Rope fixture transform missing");return *transform;
    };
    game.advance(0);
    // The 5 m chain spans 4 m. Arc distances 0.5, 1.5 and 2.5 from the left anchor.
    check(std::abs(pose("a").translation[0]+1.699240F)<1e-4F &&
          std::abs(pose("b").translation[1]+1.053633F)<1e-4F &&
          std::abs(pose("c").translation[1]+1.327188F)<1e-4F &&
          std::abs(pose("a").translation[0]+pose("e").translation[0])<1e-4F,
          "Gravity catenary must include parent TRS and sample at equal arc distances");
    pose("strand-tip").translation[0]=4;
    game.advance(2./60.);
    check(std::abs(pose("c").translation[0]-1.F)<1e-4F && std::abs(pose("c").translation[1])<1e-5F &&
          std::abs(pose("c").scale[1]-1.2F)<1e-5F && pose("c").scale[0]==1,
          "Taut line must stretch longitudinally without accumulating scale");
    const auto held=pose("a").translation;
    const auto lost=runtime.entity("strand-tip");
    runtime.world().destroyEntity(lost);
    const auto replacement=runtime.world().createEntity();
    check(replacement==lost,"Stale binding test must reuse the entity slot");
    runtime.world().addComponent(replacement,ecs::TransformComponent{});
    pose("carrier").translation[1]=5;
    game.advance(3./60.);
    check(pose("a").translation==held,"Lost endpoint must halt the whole line before any writes");
    RuntimeDiagnostics::instance().visitMessages([](const auto& log){
        check(std::count_if(log.begin(),log.end(),[](const auto& message){
            return message.find("[tether]")!=std::string::npos && message.find("strand-tip")!=std::string::npos;
        })==1,"Missing endpoint needs one diagnostic carrying its node id");
    });
    runtime.replaceScene(fixture);
    game.advance(1./60.);
    check(std::abs(pose("c").translation[1]+1.327188F)<1e-4F && pose("c").scale[1]==1,
          "Scene replacement must rebind both anchors and restore the original scale");

    // A deep bend turns the last tangent nearly parallel to the world X axis.
    // Projecting X independently on each section adds a spurious twist.
    fixture.nodes[2].translation={-2,-4,0};
    setup["systems"][0]["config"]["lines"][0].update(Json{
        {"bend",{1.2,-1,.14}},{"rollDegrees",90},{"twistDegrees",90}});
    RuntimeLifecycle vertical;vertical.loadScene(fixture);vertical.start();
    GameRuntime cable(vertical,registry,setup);
    cable.advance(1./60.);
    internal::Vector3 previousNormal{};
    for(const auto id:{"a","b","c","d","e"}) {
        const auto* link=vertical.world().tryGet<ecs::TransformComponent>(vertical.entity(id));
        check(link!=nullptr,"Missing bent rope section");
        const auto world=scene::composeTrs(link->translation,link->rotation,link->scale);
        const internal::Vector3 normal{world[8],world[9],world[10]};
        check(std::abs(internal::dot(previousNormal,normal))<.05F,
              "A near-horizontal tangent must not twist the transported section frame");
        previousNormal=normal;
    }
}

// A suspended cord is pulled sideways. The driven end moves immediately,
// but the middle should follow later and come to rest under its own weight.
void suspendedCord() {
    using Vec = internal::Vector3;
    using Json = nlohmann::json;
    SceneDocument fixture;
    for (const auto* id : {"start","end","a","b","c","d","e","f","g","h","i"}) {
        SceneNode node;
        node.id=id;
        fixture.nodes.push_back(node);
    }
    fixture.nodes[1].translation={3,0,0};
    const Json line={{"start",{{"node","start"}}},{"end",{{"node","end"}}},
                     {"lengthMeters",3.6},{"links",{"a","b","c","d","e","f","g","h","i"}},
                     {"dynamics",{{"acceleration",9.81},{"dampingPerSecond",3.5}}}};
    auto setup=Project::emptyRuntimeConfiguration();
    setup["systems"].push_back({{"id","tether"},{"config",{{"lines",Json::array({line})}}}});
    RuntimeLifecycle runtime;
    runtime.loadScene(fixture);
    runtime.start();
    GameRuntime game(runtime,application::systems(),setup);
    auto pose=[&](const char* id)->ecs::TransformComponent& {
        auto* value=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity(id));
        check(value!=nullptr,"Missing cord transform");
        return *value;
    };
    auto tip=[&](const char* id,float side) {
        const auto& p=pose(id);
        return internal::transformPosition(scene::composeTrs(p.translation,p.rotation,p.scale),{0,side*.2F,0});
    };
    auto distance=[](Vec a,Vec b){return internal::vectorLength(internal::subtract(a,b));};
    game.advance(0.);
    const auto startShape=pose("e").translation;
    auto checkJoints=[&] {
        Vec pin=pose("start").translation;
        for(const auto* id : {"a","b","c","d","e","f","g","h","i"}) {
            check(distance(pin,tip(id,1))<.0001F,"Slack cord lost a pin or opened a gap");
            check(pose(id).scale[1]==1,"Slack cord must keep the model length");
            pin=tip(id,-1);
        }
        check(distance(pin,pose("end").translation)<.0001F,"Cord lost the moving pin");
    };
    checkJoints();
    for (int step=1;step<=6;++step) {
        pose("end").translation[2]=.02F*static_cast<float>(step);
        game.advance(1./60.);
        checkJoints();
    }
    const auto mid=pose("e").translation;
    check(std::abs(mid[2])<.025F && pose("i").translation[2]>.055F,
          "Motion must travel from the moving pin to the middle");
    runtime.pause();
    game.advance(.1);
    check(pose("e").translation==mid,"Pause must hold the cable");
    runtime.resume();
    for(int i=0;i<360;++i) {
        game.advance(1./60.);
        checkJoints();
    }
    const auto rest=pose("e").translation;
    check(std::abs(rest[2]-.06F)<.001F && rest[1]<-.5F,"Dragged cord failed to settle symmetrically");
    // A large displacement restarts the solve from the new endpoints.
    pose("end").translation={4.5F,0,0};
    game.advance(1./60.);
    check(std::abs(pose("e").scale[1]-1.25F)<.00001F && std::abs(pose("e").translation[0]-2.25F)<.00001F,
          "A taut cord must respect both pins and use uniform scale");
    pose("end").translation={3,0,0};
    game.advance(1./60.);
    checkJoints();
    check(distance(startShape,pose("e").translation)<.0001F,"Releasing a taut line must clear its tension");
    pose("end").translation={0,0,0};
    game.advance(1./60.);
    check(distance(startShape,pose("e").translation)<.0001F,"Coincident pins must hold the last pose");
    pose("end").translation={0,0,3};
    game.advance(1./60.);
    checkJoints();
    runtime.replaceScene(fixture);
    game.advance(0.);
    check(distance(startShape,pose("e").translation)<.0001F,"Rebinding must clear old cable velocities");
    checkJoints();
}

void oceanTether() {
    auto project=Project::load(std::filesystem::path(AZURE_OCEAN_PROJECT)/"project.azureproject");
    const auto original=project.startupScene;
    check(original=="assets:/ocean.azurelevel","Default ocean startup must retain the surface camera");
    project.startupScene="assets:/underwater.azurelevel";
    RuntimeLifecycle runtime;LevelSession levels(project,runtime);runtime.start();
    levels.setAutomaticRefresh(false);
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    ScriptRuntime scripts(runtime,game,levels.assets());
    scripts.setLevelSession(levels);
    game.setBeforeStep([&](double delta){scripts.update(delta);});
    using Vec=internal::Vector3;
    auto pose=[&](const std::string& id)->const ecs::TransformComponent& {
        const auto* result=runtime.world().tryGet<ecs::TransformComponent>(runtime.entity(id));
        check(result!=nullptr,"Missing observatory transform");return *result;
    };
    auto matrix=[](const auto& p){return scene::composeTrs(p.translation,p.rotation,p.scale);};
    auto distance=[](Vec a,Vec b){return internal::vectorLength(internal::subtract(a,b));};
    // Include the protective rings, instrument feet and the full tilt of the lamp housing.
    auto equipmentDistance=[](Vec p){
        auto housing=[p](float x,float z,float radius,float top){
            const auto radial=std::max(0.F,std::hypot(p[0]-x,p[2]-z)-radius);
            const auto vertical=std::max({0.F,p[1]-top,-11.50F-p[1]});
            return std::hypot(radial,vertical);
        };
        return std::min({housing(1.312F,-.324F,.48F,-8.20F),housing(2.60F,.90F,.39F,-8.89F),
                         housing(-2.79F,-1.76F,.96F,-7.21F)});
    };
    PresentationRuntime presentation(runtime,levels,false);
    std::array<std::string,18> shoal;
    for (std::size_t i=0;i<shoal.size();++i) shoal[i]="fusilier-"+std::to_string(101+i).substr(1);
    std::map<std::string,double> initial;
    auto checkAnimation=[&](unsigned step) {
        presentation.update(1./60.);
        const auto& animations=presentation.animations();
        check(presentation.errors().empty(),"Observatory animation asset failed to load");
        check(animations.size()==(step ? shoal.size()+1 : 0),"Unexpected animation count after ocean level change");
        if (!step) return;
        if (initial.empty()) {
            std::set<double> starts;
            for(const auto& record:animations) {
                if(record.node!="meadow") starts.insert(record.time);
                initial.emplace(record.node,record.time);
            }
            check(starts.size()==shoal.size() && std::abs(initial.at("meadow")-1./60.)<1.e-6,
                  "Fish must start at different phases and the meadow must start at the first step");
            for(const auto& name:shoal) check(initial.count(name)==1,"Fish animator is missing");
        }
        for(const auto& record:animations)
            check(record.clip==0 && record.loop && std::abs(record.time-initial.at(record.node)-(step-1)/60.)<1.e-6,
                  "Each animal and meadow must retain its phase and restart on level transfer");
    };
    std::array<Vec,18> priorFish{};
    float minLinkDistance=100, minHousing=100;
    constexpr std::size_t linkCount=45;
    std::array<Vec,linkCount> previous{}, velocity{}, acceleration{};
    std::array<internal::Matrix4,linkCount> priorPose{};
    std::array<std::string,linkCount> ids;
    for(std::size_t i=0;i<ids.size();++i)ids[i]="chain-"+std::to_string(101+i).substr(1);
    for(std::size_t i=0;i<ids.size();++i)previous[i]=pose(ids[i]).translation;
    game.advance(0.);
    for(std::size_t i=0;i<ids.size();++i)
        check(distance(previous[i],pose(ids[i]).translation)<.0001F,"Authored link jumped on entering play");
    float maxFit=0,maxPitch=0,maxStep=0,maxBend=0,maxStretch=0,maxDot=0,minEquipment=100;
    float maxAcceleration=0, maxJerk=0, midSpeed=0, maxTurn=0;
    constexpr unsigned warmup=36;
    for(unsigned frame=0;frame<warmup+1440;++frame) {
        game.advance(1./60.);
        checkAnimation(frame+1);
        // Real-time play exposes the preroll. Check geometry from the first step.
        const auto buoy=matrix(pose("navigation-buoy"));
        const auto upper=internal::transformPosition(buoy,{0,-1.26F,0});
        const auto& mount=pose("station");
        const auto station=matrix(mount);
        const auto unit=std::min({std::abs(mount.scale[0]),std::abs(mount.scale[1]),std::abs(mount.scale[2])});
        const auto toStation=scene::inverseAffine(station);
        const auto lower=internal::transformPosition(station,{0,-10.17F,0});
        Vec normal{}, pin=upper;
        for(std::size_t i=0;i<ids.size();++i) {
            const auto& link=pose(ids[i]);
            const auto transform=matrix(link);
            const Vec current{transform[8],transform[9],transform[10]};
            check(std::isfinite(internal::vectorLength(link.translation)) &&
                  std::isfinite(internal::vectorLength(link.rotation)) &&
                  link.scale==Vec{1,1,1},"An observatory link stretched or lost its pose");
            if(frame>0) {
                // Relative rotation remains continuous across wrapped Euler angles.
                float trace=0;
                for (int j : {0,1,2,4,5,6,8,9,10}) trace+=priorPose[i][j]*transform[j];
                maxTurn=std::max(maxTurn,std::acos(std::clamp(.5F*(trace-1.F),-1.F,1.F)));
            }
            priorPose[i]=transform;
            maxStretch=std::max({maxStretch,std::abs(link.scale[0]),link.scale[1],std::abs(link.scale[2])});
            minEquipment=std::min(minEquipment,unit*equipmentDistance(internal::transformPosition(toStation,link.translation)));
            maxFit=std::max(maxFit,distance(pin,internal::transformPosition(transform,{0,.12F,0})));
            pin=internal::transformPosition(transform,{0,-.12F,0});
            if(i>0) {
                maxPitch=std::max(maxPitch,std::abs(distance(previous[i-1],link.translation)-.24F*link.scale[1]));
                const float alignment=std::abs(internal::dot(current,normal));
                if(!(alignment<.1F))throw std::runtime_error("Adjacent link planes must alternate at step "+
                    std::to_string(frame+1)+" ("+ids[i-1]+", "+ids[i]+") dot="+std::to_string(alignment));
                maxDot=std::max(maxDot,alignment);
            }
            normal=current;
            if(frame>warmup) {
                const Vec v=internal::scaleVector(internal::subtract(link.translation,previous[i]),60.F);
                const Vec a=internal::scaleVector(internal::subtract(v,velocity[i]),60.F);
                maxStep=std::max(maxStep,distance(previous[i],link.translation));
                if(i==linkCount/2)midSpeed=std::max(midSpeed,internal::vectorLength(v));
                if(frame>warmup+1)maxAcceleration=std::max(maxAcceleration,internal::vectorLength(a));
                if(frame>warmup+2)maxJerk=std::max(maxJerk,60.F*distance(a,acceleration[i]));
                velocity[i]=v;
                acceleration[i]=a;
            }
            maxBend=std::max(maxBend,std::hypot(link.translation[0],link.translation[2]));
            previous[i]=link.translation;
        }
        maxFit=std::max(maxFit,distance(pin,lower));
        // The animated bounds include the tail and both pectoral fins at every key.
        for(std::size_t i=0;i<shoal.size();++i) {
            const auto& fish=pose(shoal[i]);
            const auto transform=matrix(fish);
            const auto centre=internal::transformPosition(transform,{-.033F,0,0});
            const float radius=.254F*fish.scale[0];
            for (const auto& link:previous)
                minLinkDistance=std::min(minLinkDistance,distance(centre,link)-radius-.16F*maxStretch);
            minHousing=std::min(minHousing,unit*equipmentDistance(internal::transformPosition(toStation,centre))-radius);
            if(frame>warmup) {
                const auto delta=internal::subtract(fish.translation,priorFish[i]);
                const auto speed=60.F*internal::vectorLength(delta);
                const Vec forward{transform[0],transform[1],transform[2]};
                check(speed>.3F && speed<1.8F &&
                      internal::dot(internal::normalize(delta),internal::normalize(forward))>.999F,
                      "A fish stopped, teleported or failed to face its direction of travel");
            }
            priorFish[i]=fish.translation;
        }
        if(frame==warmup || frame==warmup+1080 || frame==warmup+1439) {
            const auto view=game.renderCamera();
            check(view.node=="camera" && view.view && (frame==warmup ? view.view->position[1]>1 : view.view->position[1]<-5),
                  "An enabled scene camera must retain its scripted dive with orbit controls installed");
        }
    }
    // Bound each link by the sphere enclosing its 0.32 m model.
    const float clearance=minEquipment-.16F*maxStretch;
    std::cout<<"Observatory tether (36 preroll + 1440 film steps): attachment error "<<maxFit<<" m, pitch error "<<maxPitch
             <<" m, peak step "<<maxStep<<" m, bend "<<maxBend<<" m, stretch "<<maxStretch
             <<", peak adjacent normal dot "<<maxDot<<", equipment clearance >= "<<clearance<<" m\n";
    std::cout<<"Middle link speed <= "<<midSpeed<<" m/s, peak acceleration "<<maxAcceleration
             <<" m/s^2, peak jerk "<<maxJerk<<" m/s^3, peak link turn "<<maxTurn<<" rad\n";
    std::cout<<"School clearance from moving links >= "<<minLinkDistance
             <<" m and instruments >= "<<minHousing<<" m\n";
    check(minLinkDistance>0 && minHousing>0,"Fish must swim clear of the tether and the equipment");
    check(maxTurn<.035F,"No link should turn more than two degrees in a fixed step");
    check(clearance>maxStep,"Links must clear the instrument housings throughout interpolation");
    check(maxFit<.0001F && maxPitch<.001F && maxStep<.05F && maxBend>.25F,
          "Pins, spacing and continuous buoy motion must hold for the full shot");
    check(midSpeed>.1F && midSpeed<2.5F && maxAcceleration<15.F && maxJerk<160.F,
          "The chain must respond to the buoy without alternating impulses at the pins");
    check(scripts.errors().empty(),"The observation camera, light and fish scripts must remain active");
    for(const auto& scene:{original,project.startupScene}) {
        levels.request(scene);
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
        while(levels.loading() && std::chrono::steady_clock::now()<deadline) {
            levels.poll();
            if(levels.loading())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(levels.currentReference()==scene && !levels.loading() && levels.lastError().empty(),"Ocean level transfer failed");
        game.advance(1./60.);
        checkAnimation(scene==original ? 0u : 1u);
        check((runtime.entity("chain-01")!=ecs::kInvalidEntity)==(scene!=original),"Tether must be scoped to the station");
    }
    const auto upper=internal::transformPosition(matrix(pose("navigation-buoy")),{0,-1.26F,0});
    check(distance(upper,internal::transformPosition(matrix(pose("chain-01")),{0,.12F,0}))<.008F &&
          scripts.errors().empty(),"Returning from the surface must rebind the chain before drawing");
}

void inspectorProject() {
    const auto project=Project::load(std::filesystem::path(AZURE_INSPECTOR_PROJECT)/"project.azureproject");
    check(project.runtimeConfiguration.at("systems").size()==2,"Inspector must use two independent shared systems");
    RuntimeLifecycle runtime;LevelSession levels(project,runtime);runtime.start();
    GameRuntime game(runtime,application::systems(),application::configuration(project));
    ScriptRuntime scripts(runtime,game,levels.assets());
    game.setBeforeStep([&](double delta) { scripts.update(delta); });
    unsigned selected=0;
    game.setInteractionHandler([&](const auto& event) { ++selected;scripts.dispatchInteraction(event); });
    game.input().key(70,true);game.advance(1.0/60);game.advance(1.0/60);
    check(game.hasCamera()&&selected==1,"Inspector must select an asset through generic interaction and an orbit camera");
    check(!runtime.world().has<game::Character>(runtime.entity("observer")),"Inspector observer must not depend on character movement");
    const auto* target=runtime.world().tryGet<game::Interactable>(runtime.entity("asset-a"));
    check(target&&!target->enabled&&target->prompt=="Selected by observer","Inspector Lua must consume the production interaction event");
    check(game.interactionTarget()&&game.interactionTarget()->node=="asset-b","Disabled asset must select the next generic target");
    check(scripts.errors().empty(),"Inspector scripts must remain valid");
    levels.request(project.startupScene);
    for(unsigned i=0;i<1000&&levels.loading();++i) { levels.poll();std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    check(!levels.loading()&&levels.lastError().empty(),"Inspector level must reopen");game.advance(1.0/60);
    check(game.hasCamera()&&!game.input().down("select-asset")&&game.interactionTarget()->node=="asset-a","Inspector reopen must restore camera, inputs and assets");
}
int main() { try {
    RuntimeLifecycle runtime; SceneDocument scene;
    SceneNode actor; actor.id="actor"; scene.nodes.push_back(actor);
    SceneNode asset; asset.id="asset"; asset.translation={0,0,1}; scene.nodes.push_back(asset);
    runtime.loadScene(scene); runtime.start();
    const auto target=runtime.entity("asset");
    runtime.world().addComponent(target,game::Interactable{});
    exploration::Collectible annotation; annotation.collected=true;
    runtime.world().addComponent(target,annotation);
    PhysicsWorld physics; InteractionRuntime interactions;
    check(interactions.select(runtime,physics,runtime.entity("actor")).has_value(),
        "A generic asset target must remain selectable regardless of application task annotation");
    interactions.setPolicy([](const auto&,auto,auto) { return false; });
    check(!interactions.select(runtime,physics,runtime.entity("actor")),"Application policy must filter generic targets");
    interactions.setPolicy({});check(interactions.select(runtime,physics,runtime.entity("actor")).has_value(),"Missing policy must allow a valid target");
    composition();projectSelection();configuration();transitionInput();dynamicInput();inspectorProject();oceanBuoyancy();
    tetherRope();suspendedCord();oceanTether();
    std::cout<<"Generic target selection passed\n";
} catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; } }

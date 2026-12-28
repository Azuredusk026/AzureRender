#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/ScriptRuntime.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/ComponentCodec.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
void check(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}

void checkAnimationInputs(const std::filesystem::path& root, AssetDatabase& assets) {
    std::ofstream(root/"assets/inputs.json") << R"({
        "schemaVersion":6,"initial":"idle",
        "parameters":[{"name":"ready","type":"bool","default":false},
                      {"name":"index","type":"int","default":0},
                      {"name":"weight","type":"float","default":0},
                      {"name":"start","type":"trigger"}],
        "states":[{"name":"idle","clip":0},{"name":"active","clip":1}],
        "transitions":[{"from":"idle","to":"active","conditions":[
            {"parameter":"ready","value":true},{"parameter":"index","value":2},
            {"parameter":"weight","op":">","value":0.2},{"parameter":"start"}]},
            {"from":"active","to":"idle","conditions":[{"parameter":"index","value":2}]}]
    })";
    const auto script = root/"assets/animate.lua";
    std::ofstream(script) << R"(
        local sent = false
        function update(dt)
            if sent then return end
            self:set_animation_parameter('ready','bool',true)
            self:set_animation_parameter('index','int',2)
            self:set_animation_parameter('weight','float',0.25)
            self:trigger_animation('start')
            sent = true
        end
    )";
    assets.refresh();
    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "actor";
    runtime.loadScene(scene);
    runtime.start();
    const auto actor = runtime.entity("actor");
    runtime.world().addComponent(actor,game::Script{"assets:/animate.lua",true});
    runtime.world().addComponent(actor,game::Animator{"assets:/inputs.json","idle"});
    GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
    PresentationRuntime presentation(runtime,assets,false);
    ScriptRuntime scripts(runtime,game,assets);
    scripts.setAudioTransport(presentation);
    const auto tick = [&] {
        scripts.update(1./60);
        presentation.update(1./60);
        check(presentation.errors().empty() && presentation.animations().size()==1,"Animator must remain active");
        return presentation.animations().front().clip;
    };
    check(tick()==1 && scripts.errors().empty(),"Lua parameters must reach the live graph");
    check(tick()==0 && tick()==0,"A consumed trigger must not repeat");
    for (const auto* invalid : {
        "function update(dt) self:set_animation_parameter('weight','int',1) end",
        "function update(dt) self:set_animation_parameter('ready','bool',1) end",
        "function update(dt) self:set_animation_parameter('index','int',2.5) end",
        "function update(dt) self:set_animation_parameter('start','bool',true) end",
        "function update(dt) self:trigger_animation('ready') end",
        "function update(dt) self:trigger_animation('missing') end",
        "function init() self:trigger_animation('start') end"}) {
        const auto previous = scripts.errors().size();
        std::ofstream(script) << invalid;
        scripts.reloadChanged();
        check(tick()==0 && scripts.errors().size()>previous,"Invalid Lua inputs must preserve animation state");
    }
}

void checkLayerInputs(const std::filesystem::path& root, AssetDatabase& assets) {
    using Json = nlohmann::json;
    auto graph = Json::parse(R"({
        "schemaVersion":7,"initial":"idle",
        "parameters":[{"name":"MotionType","type":"int","default":0},
                      {"name":"Facial","type":"int","default":0},
                      {"name":"MouthWeight","type":"float","default":0},
                      {"name":"LookAt","type":"float","default":0}],
        "states":[{"name":"idle","clip":0},{"name":"walk","clip":1}],
        "transitions":[{"from":"idle","to":"walk","conditions":[{"parameter":"MotionType","value":2}]}],
        "graphLayers":[
          {"id":"gaze","graph":{"schemaVersion":6,"initial":"look","states":[
            {"name":"look","clip":0,"loop":false,"duration":0.25,"timeParameter":"LookAt"}],"transitions":[]}},
          {"id":"face","graph":{"schemaVersion":6,"initial":"rest","states":[
            {"name":"rest","clip":0},{"name":"smile","clip":1}],"transitions":[
            {"from":"rest","to":"smile","conditions":[{"parameter":"Facial","value":1}]}]}},
          {"id":"speech","weightParameter":"MouthWeight","graph":{"schemaVersion":6,"initial":"say",
            "states":[{"name":"say","clip":0}],"transitions":[]}}]})");
    for (const auto* id : {"hands","breath"}) {
        auto layer = graph.at("graphLayers").back();
        layer["id"] = id;
        layer.erase("weightParameter");
        graph["graphLayers"].push_back(layer);
    }
    graph["eventTracks"] = Json::parse(R"([{"clip":0,"duration":1,"events":[{
        "name":"entry","seconds":0,"ordinal":0,"sourceSeconds":0,"source":"idle.anim",
        "intParameter":0,"floatParameter":0,"data":"","objectReferenceParameter":{},"messageOptions":0
    }]}])");
    std::ofstream(root/"assets/layers.json") << graph;
    std::ofstream(root/"assets/dialogue.lua") << R"(
        local first = true
        function update(dt)
            if first then
                self:set_linked_animation_parameters({"prop"}, {{"MotionType",2}})
                self:set_animation_parameters({{"Facial",1},{"LookAt",0.75},{"MouthWeight",0.625}})
                self:set("azure.animator", "morphOverrides", '{"schemaVersion":1,"weights":[0.35]}')
                first = false
            else
                self:set_animation_parameters({{"LookAt",0.25},{"MouthWeight",0.0}})
            end
        end
    )";
    assets.refresh();
    RuntimeLifecycle runtime;
    SceneDocument scene;
    const auto model = std::filesystem::path(__FILE__).parent_path().parent_path()/"assets_public/gameplay/assets/hero.gltf";
    scene.resources.push_back({"rig","mesh",model});
    for (const auto* id : {"actor","prop"}) {
        auto& node = scene.nodes.emplace_back();
        node.id = id;
        node.resourceId = "rig";
    }
    runtime.loadScene(scene);
    runtime.start();
    for (const auto* id : {"actor","prop"})
        runtime.world().addComponent(runtime.entity(id), game::Animator{"assets:/layers.json","idle"});
    runtime.world().addComponent(runtime.entity("actor"),game::Script{"assets:/dialogue.lua",true});
    GameRuntime game(runtime,application::systems(),application::legacyConfiguration());
    PresentationRuntime presentation(runtime,assets,false);
    ScriptRuntime scripts(runtime,game,assets);
    scripts.setAudioTransport(presentation);
    for (int i = 0; i < 2; ++i) {
        scripts.update(1./60);
        presentation.update(1./60);
        if (!scripts.errors().empty()) throw std::runtime_error(scripts.errors().back());
        if (!presentation.errors().empty()) throw std::runtime_error(presentation.errors().back());
        check(presentation.animations().size()==2,"Linked actors must stay active");
        for (const auto& frame : presentation.animations()) {
            const auto& layers = frame.clipLayers;
            const bool actor = frame.node == "actor";
            check(frame.clip==1 && layers.size()==5,"Linked motion and five live layers");
            check(layers[1].state==(actor ? "smile" : "rest"), "Local facial state leaked to a prop");
            check(layers[0].samples.at(0).time==(actor ? (i ? .0625 : .1875) : 0.), "Gaze sampling or batch rollback");
            check(layers[2].effectiveWeight()==(actor && !i ? .625F : 0.F), "Live mouth gain");
            check(layers[3].time > 0 && layers[4].time > 0, "Independent clocks must keep advancing");
            if (actor) check(frame.morphOverrides.size()==1 && std::abs(frame.morphOverrides[0]-.35F)<1e-6F,
                             "Dialogue blend shape override");
        }
    }
    std::ofstream(root/"assets/dialogue.lua") << R"(
        function update(dt)
            self:play_animation_state("idle", {{"MotionType",0},{"MouthWeight",0.5}})
            assert(self:get("azure.animator","state") == "idle")
            assert(#self:take_animation_events() == 0)
        end
    )";
    scripts.reloadChanged();
    for (int i = 0; i < 3; ++i) {
        scripts.update(1./60);
        presentation.update(1./60);
        if (!scripts.errors().empty()) throw std::runtime_error(scripts.errors().back());
        check(presentation.errors().empty() && presentation.animations().size()==2, "State play lost an animator");
        for (const auto& frame : presentation.animations()) {
            if (frame.node=="prop") {
                check(frame.clip==1 && frame.time>.033, "State play leaked to linked actor");
                continue;
            }
            check(frame.clip==0 && frame.blend==1 && std::abs(frame.time-1./60)<1e-7,
                  "Explicit playback must restart, even on the current state");
            check(frame.clipLayers.size()==5 && frame.clipLayers[1].state=="smile" &&
                  frame.clipLayers[2].effectiveWeight()==.5F && frame.clipLayers[4].time>.033,
                  "Immediate playback reset independent graph layers");
        }
    }
    const auto entry = presentation.takeAnimationEvents(runtime.entity("actor"));
    check(entry.size()==1 && entry.at(0).at(0)=="entry", "Expected one new entry event");
    for (const auto* invalid : {
        R"(self:play_animation_state("unknown", {{"LookAt",1}}))",
        R"(self:play_animation_state("walk", {{"LookAt",1},{"MouthWeight",false}}))",
        R"(self:set_animation_parameters({{"LookAt",1},{"MouthWeight",false}}))",
        R"(self:set_animation_parameters({{"LookAt",0},{"LookAt",1}}))",
        R"(self:set_linked_animation_parameters({"prop","missing"}, {{"LookAt",1}}))",
        R"(self:set_linked_animation_parameters({"actor"}, {{"LookAt",1}}))",
        R"(self:set_animation_parameters({[1]={"LookAt",0},[3]={"Facial",1}}))",
        R"(self:set_animation_parameters({{"LookAt",0,extra=1}}))"}) {
        std::ofstream(root/"assets/dialogue.lua") << "function update(dt) " << invalid << " end";
        scripts.reloadChanged();
        check(scripts.activeCount()==1,"Invalid-input script must load before checking its callback");
        scripts.update(1./60);
        presentation.update(1./60);
        // Consecutive identical errors are coalesced. Each failed callback
        // must still deactivate the offending script.
        check(scripts.activeCount()==0 && !scripts.errors().empty() &&
              presentation.errors().empty() && presentation.animations().size()==2,
              "Malformed animation batches must be rejected without losing the actors");
        for (const auto& frame : presentation.animations())
            check(frame.clip==(frame.node=="actor" ? 0u : 1u) &&
                  frame.clipLayers.at(0).samples.at(0).time==(frame.node=="actor" ? .0625 : 0.),
                  "An invalid animation batch mutated a live input");
    }
}

int main(){const auto root=std::filesystem::temp_directory_path()/"azure_script_entity_contract";
try{
    std::filesystem::remove_all(root);Project::create(root,"Entity queries");auto project=Project::load(root/"project.azureproject");
    const auto script=root/"assets/controller.lua";
    auto write=[&](const char* text){std::ofstream(script)<<text;};
    write("function init() local target=self:find('target'); target:set('azure.transform','translation',{2,3,4}); error('transaction rollback') end");
    AssetDatabase assets(project);assets.refresh();RuntimeLifecycle runtime;SceneDocument scene;
    for(const char* id:{"hero","target"}){SceneNode node;node.id=id;scene.nodes.push_back(node);}runtime.loadScene(scene);runtime.start();
    auto hero=runtime.entity("hero"),target=runtime.entity("target");
    runtime.world().addComponent(hero,game::Script{"assets:/controller.lua",true});GameRuntime game(runtime,application::systems(),application::legacyConfiguration());ScriptRuntime scripts(runtime,game,assets);
    scripts.update(1.0/60);check(!scripts.errors().empty()&&scripts.errors().back().find("transaction rollback")!=std::string::npos,"Failed init must execute bounded entity lookup");
    check(runtime.world().tryGet<ecs::TransformComponent>(target)->translation[0]==0,"Failed init must roll back other entity properties");
    write("local target; function init() target=self:find('target'); target:set('azure.transform','translation',{2,3,4}); assert(self:find('missing')==nil) end function interact(actor) self:set('azure.transform','translation',{8,0,0}) end function update(dt) target:get('azure.transform','translation') end");
    scripts.reloadChanged();scripts.update(1.0/60);
    check(scripts.activeCount()==1&&runtime.world().tryGet<ecs::TransformComponent>(target)->translation[0]==2,"Successful init must commit all queried entities");
    scripts.dispatchInteraction({target,hero,"target","hero","",runtime.sceneRevision()});
    check(runtime.world().tryGet<ecs::TransformComponent>(hero)->translation[0]==8,"Interaction callback must use normal script guards");
    runtime.world().destroyEntity(target);SceneNode replacement;replacement.id="replacement";runtime.deferSpawn(replacement);runtime.beginFrame(1.0/60);scripts.update(1.0/60);
    check(scripts.activeCount()==0&&scripts.errors().back().find("handle is stale")!=std::string::npos,"Saved query handles must reject numeric entity reuse");
    write("function init() self:remove_component('azure.rigid-body'); self:spawn('marker','',{1,2,3}); error('abort structural effects') end");
    runtime.world().addComponent(hero,game::RigidBody{});scripts.reloadChanged();runtime.beginFrame(1.0/60);
    check(runtime.world().has<game::RigidBody>(hero)&&runtime.entity("marker")==ecs::kInvalidEntity,"Failed init must isolate structural effects");
    write("function init() self:remove_component('azure.rigid-body'); self:spawn('marker','',{1,2,3}) end");scripts.reloadChanged();runtime.beginFrame(1.0/60);
    check(!runtime.world().has<game::RigidBody>(hero)&&runtime.entity("marker")!=ecs::kInvalidEntity,"Successful structural effects must commit at a frame boundary");
    checkAnimationInputs(root,assets);
    checkLayerInputs(root,assets);
    std::cout<<"Lua entity queries, cross-entity init transaction, stale handles, interaction and structural effects passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';std::filesystem::remove_all(root);return 1;}
std::filesystem::remove_all(root);}

#include "plugins/narrative/stages/Layered2DStageAdapter.hpp"
#include "plugins/narrative/stages/Scene3DStageAdapter.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/camera/GameCameraService.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using namespace azurerender::narrative;
using Json = nlohmann::json;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class F> void reject(F action, const char* message) {
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

void interruptions(const Json& scene, RuntimeLifecycle& runtime) {
    auto catalog=std::make_shared<const NarrativeCommandRegistry>(Json::parse(R"({
      "version":1,"commands":[
        {"id":"Play","handler":"stage.play","execution":"stage","timeline":true,
         "category":"Stage","color":"#112233","inputs":[{"id":"in"}],"outputs":[{"id":"next"}],
         "parameters":[{"id":"target","type":"string","default":"box"},{"id":"motion","type":"string","default":"lift"}]}
      ]})"));
    auto program=std::make_shared<const NarrativeProgram>(Json::parse(R"({
      "storyVersion":2,"id":"pause","revision":1,"start":"line","variables":{},
      "nodes":[{"id":"line","text":"A","duration":1,"ending":true,"cues":[
        {"id":"raise","time":0,"type":"Play","params":{"target":"box","motion":"lift"}}
      ]}]})"),std::move(catalog));
    struct Skin final : IPresentationSkin { void show(const DialoguePage&) override {} } skin;
    int fired=0;
    Scene3DStageAdapter stage(scene,runtime,[&](auto,const auto&){++fired;});
    NarrativeExecutor player(program);
    present(player,stage,skin);
    for (int i=0; i<80; ++i) {
        player.interrupt("line",Json::object());
        present(player,stage,skin);
        present(player,stage,skin);
        player.advance();
        present(player,stage,skin);
        check(fired==i+2,"Returning to a suspended frame retriggered its animation");
    }
}

void exercise(const std::filesystem::path& project) {
    // One set of stage actions, two independent bindings. No script dispatch.
    const auto flat = Json::parse(R"({
      "version":1,"adapter":"layered-2d","pixelsPerUnit":40,"targets":{"box":"square"},
      "initialShot":"wide","shots":{"wide":{"x":0},"detail":{"x":16,"zoom":1.25}},
      "motions":{"lift":{"keys":[{"time":0},{"time":1,"y":2,"yaw":60,"scale":1.5}]}}
    })");
    auto space = flat;
    space.erase("pixelsPerUnit");
    space["adapter"]="scene-3d";
    space["targets"]["box"]="cube";
    space["shots"]={{"wide","camera-a"},{"detail","camera-b"}};
    space["motions"]["lift"]["trigger"]="raise";
    auto scene=std::make_shared<Layered2DScene>();
    scene->items.emplace_back().id="square";
    scene->size={640,360};
    Layered2DState layers;
    Layered2DStageAdapter board(flat,scene,layers);
    SceneDocument model;
    for (const auto* id : {"camera-a","camera-b","cube","unrelated"}) model.nodes.emplace_back().id=id;
    model.nodes[0].translation={0,0,6};
    model.nodes[1].translation={1,0,4};
    model.nodes[2].translation={-1,0,0};
    RuntimeLifecycle runtime;
    runtime.loadScene(model);
    runtime.start();
    for (const auto* name : {"camera-a","camera-b"})
        runtime.world().addComponent(runtime.entity(name),game::GameCamera{});
    const auto cube=runtime.entity("cube");
    runtime.world().addComponent(cube,game::Animator{"assets:/motion.json","idle"});
    AssetDatabase assets(Project::load(project));
    PresentationRuntime presentation(runtime,assets,false);
    int triggers=0;
    Scene3DStageAdapter stage(space,runtime,[&](ecs::Entity entity,const std::string& trigger) {
        check(entity==cube && trigger=="raise","Incorrect animation target");
        presentation.setAnimationParameters(entity,{{trigger,true}},"trigger");
        ++triggers;
    });
    const std::string node="intro", cut="stage.camera", move="stage.transform", play="stage.play";
    const Json shot{{"shot","detail"}}, pose{{"target","box"},{"x",2}}, lift{{"target","box"},{"motion","lift"}};
    const StageSample frame{node,.75,{{cut,shot,"in",0},{move,pose,"in",0},{play,lift,"in",.25}},0};
    for (auto& action : frame.actions) { board.validate(action); stage.validate(action); }
    const auto before=runtime.snapshotScene();
    board.apply(frame);
    stage.apply(frame);
    const auto first=runtime.snapshotScene();
    const auto selected=resolveGameCamera(runtime,first);
    check(selected.node=="camera-b" && selected.view && selected.view->position[2]==4,"3D camera was not selected");
    check(layers.camera[0]==16 && layers.zoom==1.25F,"2D camera");
    const auto& rect=layers.poses.at("square");
    check(rect.offset[0]==80 && rect.offset[1]==-40 && rect.scale==1.25F,"2D motion");
    const auto& box=first.nodes[2];
    check(box.translation[0]==1 && box.translation[1]==1 && box.rotation[1]==30 && box.scale[0]==1.25F,"3D motion");
    check(before.nodes[3].translation==first.nodes[3].translation && triggers==0,"Preview leaked effects");
    auto live=frame;
    live.activation=1;
    stage.apply(live);
    stage.apply(live);
    check(triggers==1 && first.nodes[2].translation==runtime.snapshotScene().nodes[2].translation,
          "Trigger repeated or transforms accumulated");
    presentation.update(.05);
    check(presentation.errors().empty() && presentation.animations().size()==1 &&
          presentation.animations().front().clip==1,"Animation graph did not receive trigger");
    StageSample initial{node,0,{},0};
    stage.apply(initial);
    board.apply(initial);
    const auto reset=runtime.snapshotScene();
    check(reset.nodes[2].translation==before.nodes[2].translation && layers.poses.empty() &&
          resolveGameCamera(runtime,reset).node=="camera-a","Seeking did not restore the base pose");
    stage.apply(frame);
    check(runtime.snapshotScene().nodes[2].rotation==box.rotation && triggers==1,"Seek drift");
    const Json bad{{"target","absent"},{"x",3}};
    reject([&]{stage.validate({move,bad,"in",0});},"Missing subject");
    auto broken=flat;
    broken["targets"]["box"]="absent";
    reject([&]{Layered2DStageAdapter wrong(broken,scene,layers);},"Missing layer");
    broken=space;
    broken["motions"]["lift"]["keys"][1]["time"]=0;
    reject([&]{StageRig wrong(broken);},"Repeated motion key");
    interruptions(space,runtime);
    runtime.replaceScene(model);
    reject([&]{stage.apply(live);},"Stale 3D entity handle");
}
}

int main(int argc, char** argv) try {
    check(argc==2,"Expected a minimal project");
    exercise(std::filesystem::u8path(argv[1]));
    std::cout << "2D and 3D stage adapters, ECS cameras, animation graph and absolute seek passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}

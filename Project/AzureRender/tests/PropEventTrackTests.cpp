#include "app/ProjectRuntimeAssembly.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/ScriptRuntime.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
constexpr double step = 1.0 / 60.0;

void require(bool result, const char* error) {
    if (!result) throw std::runtime_error(error);
}

void write(const std::filesystem::path& path, const std::string& text) {
    std::ofstream output(path);
    output << text;
    require(static_cast<bool>(output), "Cannot write prop event fixture");
}

LoadedAsset testModel(const char* cube) {
    auto model = loadGltfAsset(cube);
    require(model.nodes.size() == 1, "Expected one public cube root");
    auto child = model.nodes[0];
    child.name = "marker";
    child.parent = 0;
    child.translation = {0.4F, 0.2F, 0};
    model.nodes.push_back(child);
    for (const auto& keys : {std::array<float,3>{0,0,0}, {0,.15F,.3F}, {.3F,.44F,.3F}, {.3F,.15F,0}}) {
        AssetAnimation clip;
        clip.endTime = 0.2F;
        clip.samplers.push_back({{0,.1F,.2F}, {{keys[0],0,0,0},{keys[1],0,0,0},{keys[2],0,0,0}}});
        clip.channels.push_back({0,0,AssetAnimationPath::Translation});
        model.animations.push_back(std::move(clip));
    }
    return model;
}

Json run(const std::filesystem::path& root, const char* module, const char* cube) {
    Project::create(root,"Prop event track");
    std::ifstream library(std::filesystem::u8path(module),std::ios::binary);
    require(static_cast<bool>(library), "Cannot open the prop event library");
    std::ostringstream body;
    body << library.rdbuf();
    write(root/"assets/missing-driver.lua",body.str()+R"(
function init()
    new_prop_event_track(self,{cue={{time=0,node="missing",state="play"}}})
end
)");
    body << R"(
local track, active, previous, generation
function init()
    track = new_prop_event_track(self, {cue={
        {time=.1,node="signal-arm",state="sweep",restart="sweep-restart"},
        {time=.3,node="signal-arm",state="hold"},
        {time=.9,node="signal-arm",state="return"}
    }})
end
function update()
    local input = self:get("azure.transform","translation")
    if input[2] ~= generation then
        previous = active
        active, generation = track:begin("cue"), input[2]
    end
    if previous then assert(track:advance(previous, 1) == 0) end
    if input[3] == 1 then
        assert(track:cancel(active))
        assert(track:advance(active, 1) == 0)
        return
    end
    track:advance(active,input[1] / 60)
end
)";
    write(root/"assets/driver.lua",body.str());
    write(root/"assets/prop-graph.json",R"({
        "schemaVersion":1,"initial":"idle","transitions":[],
        "states":[{"name":"idle","clip":0,"loop":false},{"name":"sweep","clip":1,"loop":false},
                  {"name":"sweep-restart","clip":1,"loop":false},{"name":"hold","clip":2,"loop":true},
                  {"name":"return","clip":3,"loop":false}]
    })");
    auto project = Project::load(root/"project.azureproject");
    AssetDatabase assets(project);
    assets.refresh();
    RuntimeLifecycle runtime;
    SceneDocument scene;
    for (const char* name : {"driver","signal-arm","other-arm"}) {
        SceneNode node;
        node.id = name;
        scene.nodes.push_back(node);
    }
    runtime.loadScene(scene);
    runtime.start();
    GameRuntime game(runtime);
    const auto owner = runtime.entity("driver");
    const auto prop = runtime.entity("signal-arm");
    runtime.world().addComponent(owner,game::Script{"assets:/missing-driver.lua",true});
    {
        ScriptRuntime diagnostic(runtime,game,assets);
        diagnostic.update(step);
        require(diagnostic.errors().size()==1 &&
            diagnostic.errors().front().find("Missing prop node: missing")!=std::string::npos,
            "A missing binding must identify the target in the load error");
    }
    runtime.world().removeComponent<game::Script>(owner);
    runtime.world().addComponent(owner, game::Script{"assets:/driver.lua",true});
    runtime.world().addComponent(prop,game::Animator{"assets:/prop-graph.json","idle",true});
    runtime.world().addComponent(runtime.entity("other-arm"),game::Animator{"assets:/prop-graph.json","idle",true});
    ScriptRuntime scripts(runtime,game,assets);
    PresentationRuntime presentation(runtime,assets,false);
    const auto model = testModel(cube);
    Json rows = Json::array();
    const auto tick = [&](int sourceStep, int generation, bool cancel=false) {
        auto* input = runtime.world().tryGet<ecs::TransformComponent>(owner);
        input->translation = {static_cast<float>(sourceStep),static_cast<float>(generation),cancel?1.F:0.F};
        scripts.update(step);
        presentation.update(step);
        require(scripts.errors().empty() && presentation.errors().empty(), "Prop event fixture error");
        NodeAnimationFrame value;
        bool found = false;
        for (const auto& frame : presentation.animations()) {
            if (frame.node=="signal-arm") { value=frame;found=true; }
            if (frame.node=="other-arm") require(frame.clip==0,"Events must affect only the bound prop");
        }
        require(found,"Missing target animator frame");
        const auto pose = samplePresentedAnimationPose(model,value);
        const auto local = pose.local[0].translation[0];
        const auto child = pose.nodeWorldMatrices[1][12];
        const auto progress = std::min(value.time / .2, 1.0);
        const auto period = std::fmod(value.time,.2) / .2;
        const std::array<double,4> locations{0, .3*progress, .3+.14*(1-std::abs(2*period-1)), .3*(1-progress)};
        require(std::abs(local-locations.at(value.clip))<1e-5,"The prop must match the authored local trajectory");
        require(std::abs(child-locations.at(value.clip)-.4)<1e-5,"Child world transform must include the parent stroke");
        rows.push_back({{"sourceSeconds",sourceStep*step},{"generation",generation},{"clip",value.clip},
                        {"propSeconds",value.time},{"loop",value.loop},{"localX",local},{"markerWorldX",child}});
        return value;
    };
    for (int i=0;i<=72;++i) {
        auto frame = tick(i,1);
        const unsigned clip = i<6 ? 0 : i<18 ? 1 : i<54 ? 2 : 3;
        require(frame.clip==clip && frame.loop==(clip==2),"Expected authored start, loop and finish boundaries");
        if (i==6 || i==18 || i==54)
            require(std::abs(frame.time-step)<1e-10,"Prop must start at its first step on the authored cue");
        if (i==36) require(frame.time>.2,"The looping segment must continue through its first cycle");
    }
    require(tick(0,2).clip==3,"A retrigger must leave the prop in its end pose until the next cue");
    require(tick(6,2).clip==1,"Retrigger must dispatch the first stroke again");
    auto reentered=tick(6,3);
    require(reentered.clip==1 && std::abs(reentered.time-step)<1e-10,
        "Retrigger while already in the same stroke must reset its native clip clock");
    require(tick(12,3,true).clip==1,"Cancel must stop forwarding events");
    require(tick(54,3).clip==1,"A stale advance must not send a cancelled return event");
    return rows;
}
}

int main(int argc, char** argv) {
    if (argc!=3 && argc!=4) return 2;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = std::filesystem::temp_directory_path()/("azure_prop_events_"+std::to_string(nonce));
    int result = 0;
    try {
        const auto trace = run(root,argv[1],argv[2]);
        if(argc==4) write(std::filesystem::u8path(argv[3]),trace.dump(2)+"\n");
        std::cout << "Recorded " << trace.size() << " Lua and presentation steps\n";
    } catch(const std::exception& error) {
        std::cerr << error.what() << '\n';
        result=1;
    }
    std::filesystem::remove_all(root);
    return result;
}

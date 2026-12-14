#include "app/ProjectRuntimeAssembly.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/LevelSession.hpp"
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
constexpr double simulationStepSeconds = 1.0 / 60.0;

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
    const auto registry = reflection::makeRuntimeRegistry();
    const game::Script authoredDriver{"assets:/driver.lua",true};
    const game::Animator signalAnimator{"assets:/prop-graph.json","idle",true};
    auto otherAnimator = signalAnimator;
    otherAnimator.startTime = .125F;
    const Json level = {
        {"schemaVersion",1}, {"id","prop-events"}, {"resources",Json::array()},
        {"nodes",Json::array({
            {{"id","driver"},{"components",{{"azure.script",registry.encode("azure.script",&authoredDriver)}}}},
            {{"id","signal-arm"},{"components",{{"azure.animator",registry.encode("azure.animator",&signalAnimator)}}}},
            {{"id","other-arm"},{"components",{{"azure.animator",registry.encode("azure.animator",&otherAnimator)}}}}
        })}
    };
    write(root/"assets/prop-events.azurelevel",level.dump());
    auto project = Project::load(root/"project.azureproject");
    project.startupScene = "assets:/prop-events.azurelevel";
    RuntimeLifecycle runtime;
    LevelSession levels(project,runtime);
    runtime.start();
    auto& assets = levels.assets();
    GameRuntime game(runtime);
    const auto owner = runtime.entity("driver");
    const auto prop = runtime.entity("signal-arm");
    auto* driver = runtime.world().tryGet<game::Script>(owner);
    require(driver && driver->asset == authoredDriver.asset,"The level must load the authored event driver");
    driver->asset = "assets:/missing-driver.lua";
    {
        ScriptRuntime diagnostic(runtime,game,assets);
        diagnostic.update(simulationStepSeconds);
        require(diagnostic.errors().size()==1 &&
            diagnostic.errors().front().find("Missing prop node: missing")!=std::string::npos,
            "A missing binding must identify the target in the load error");
    }
    driver->asset = authoredDriver.asset;
    ScriptRuntime scripts(runtime,game,assets);
    PresentationRuntime presentation(runtime,assets,false);
    const auto model = testModel(cube);
    ExpressionPose overlay;
    overlay.id = "independent-marker";
    overlay.skeletonFingerprint = expressionSkeletonFingerprint(model);
    overlay.bones.push_back({model.nodes[0].name.empty() ? "@node:0/marker" : model.nodes[0].name + "/marker"});
    constexpr float layerWeight = .5F;
    Json rows = Json::array();
    const auto tick = [&](int sourceStep, int generation, bool cancel=false) {
        auto* input = runtime.world().tryGet<ecs::TransformComponent>(owner);
        input->translation = {static_cast<float>(sourceStep),static_cast<float>(generation),cancel?1.F:0.F};
        const double layerSeconds = static_cast<double>(rows.size()) * simulationStepSeconds;
        overlay.bones[0].translation[1] = static_cast<float>(layerSeconds * .125);
        auto* animator = runtime.world().tryGet<game::Animator>(prop);
        animator->expression = expressionPoseToJson(overlay).dump();
        animator->expressionWeight = layerWeight;
        scripts.update(simulationStepSeconds);
        presentation.update(simulationStepSeconds);
        require(scripts.errors().empty() && presentation.errors().empty(), "Prop event fixture error");
        NodeAnimationFrame value;
        bool found = false;
        for (const auto& frame : presentation.animations()) {
            if (frame.node=="signal-arm") { value=frame;found=true; }
            if (frame.node=="other-arm") require(frame.clip==0,"Events must affect only the bound prop");
        }
        require(found,"Missing target animator frame");
        require(value.expression && value.expressionWeight == layerWeight, "The overlay must remain active through prop events");
        const auto pose = applyExpressionPose(model,samplePresentedAnimationPose(model,value),
                                              *value.expression,value.expressionWeight);
        const auto local = pose.local[0].translation[0];
        const auto child = pose.nodeWorldMatrices[1][12];
        const auto progress = std::min(value.time / .2, 1.0);
        const auto period = std::fmod(value.time,.2) / .2;
        const std::array<double,4> locations{0, .3*progress, .3+.14*(1-std::abs(2*period-1)), .3*(1-progress)};
        require(std::abs(local-locations.at(value.clip))<1e-5,"The prop must match the authored local trajectory");
        require(std::abs(child-locations.at(value.clip)-.4)<1e-5,"Child world transform must include the parent stroke");
        const auto layerY = pose.nodeWorldMatrices[1][13];
        require(std::abs(layerY - (.2 + layerSeconds * .125 * layerWeight)) < 1e-5,
                "The independent layer must follow its own clock across cancellation and retrigger");
        rows.push_back({{"sourceSeconds",sourceStep*simulationStepSeconds},{"generation",generation},{"clip",value.clip},
                        {"propSeconds",value.time},{"loop",value.loop},{"localX",local},{"markerWorldX",child},
                        {"overlaySeconds",layerSeconds},{"overlayWeight",value.expressionWeight},{"markerWorldY",layerY}});
        return value;
    };
    for (int i=0;i<=72;++i) {
        auto frame = tick(i,1);
        const unsigned clip = i<6 ? 0 : i<18 ? 1 : i<54 ? 2 : 3;
        require(frame.clip==clip && frame.loop==(clip==2),"Expected authored start, loop and finish boundaries");
        if (i==6 || i==18 || i==54)
            require(std::abs(frame.time-simulationStepSeconds)<1e-10,"Prop must start at its first step on the authored cue");
        if (i==36) require(frame.time>.2,"The looping segment must continue through its first cycle");
    }
    require(tick(0,2).clip==3,"A retrigger must leave the prop in its end pose until the next cue");
    require(tick(6,2).clip==1,"Retrigger must dispatch the first stroke again");
    auto reentered=tick(6,3);
    require(reentered.clip==1 && std::abs(reentered.time-simulationStepSeconds)<1e-10,
        "Retrigger while already in the same stroke must reset its native clip clock");
    require(tick(12,3,true).clip==1,"Cancel must stop forwarding events");
    require(tick(54,3).clip==1,"A stale advance must not send a cancelled return event");
    require(std::abs(tick(6,4).time-simulationStepSeconds)<1e-10 && std::abs(tick(6,5).time-simulationStepSeconds)<1e-10,
            "Repeated cue generations must each restart the target clock");
    const auto pending = tick(0,6);
    require(pending.clip==1 && std::abs(pending.time-2*simulationStepSeconds)<1e-10,
            "A pending cue must preserve the current clip and advance its clock until the trigger");
    levels.current().save(root/"assets/saved-prop-events.azurelevel");
    runtime.stop();
    presentation.update(0);
    require(presentation.animations().empty(),"Stopping must clear presented animation frames");
    rows.push_back({{"phase","stopped"},{"animationCount",presentation.animations().size()}});

    RuntimeLifecycle reopened;
    auto reopenedProject = Project::load(root/"project.azureproject");
    reopenedProject.startupScene = "assets:/saved-prop-events.azurelevel";
    LevelSession reopenedLevels(reopenedProject,reopened);
    reopened.start();
    GameRuntime newGame(reopened);
    ScriptRuntime newScripts(reopened,newGame,reopenedLevels.assets());
    PresentationRuntime newPresentation(reopened,reopenedLevels.assets(),false);
    const std::array<int,4> reopenInputs{0,5,6,6};
    for (std::size_t index=0;index<reopenInputs.size();++index) {
        const int i = reopenInputs[index];
        auto* input = reopened.world().tryGet<ecs::TransformComponent>(reopened.entity("driver"));
        input->translation = {static_cast<float>(i),1,0};
        newScripts.update(simulationStepSeconds);
        newPresentation.update(simulationStepSeconds);
        require(newScripts.errors().empty() && newPresentation.errors().empty(),"Reopened fixture error");
        const NodeAnimationFrame* frame = nullptr;
        const NodeAnimationFrame* other = nullptr;
        for (const auto& candidate : newPresentation.animations()) {
            if (candidate.node == "signal-arm") frame = &candidate;
            if (candidate.node == "other-arm") other = &candidate;
        }
        require(frame && frame->clip == (i<6 ? 0U : 1U) && !frame->expression,
                "The saved level must reopen at idle and apply only the new cue");
        const double expectedSeconds = (index%2+1)*simulationStepSeconds;
        require(std::abs(frame->time-expectedSeconds)<1e-10,
                "Reopened idle and cue clocks must each advance from their first frame");
        require(other && other->clip==0 && std::abs(other->time-(otherAnimator.startTime+(index+1)*simulationStepSeconds))<1e-10,
                "The untargeted animator must reopen at its authored offset and advance independently");
        rows.push_back({{"phase","reopened"},{"sourceSeconds",i*simulationStepSeconds},{"clip",frame->clip},
                        {"propSeconds",frame->time},{"overlayActive",static_cast<bool>(frame->expression)},
                        {"level",reopenedLevels.currentReference()},{"otherPropSeconds",other->time}});
    }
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

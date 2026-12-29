#include "editor/EditorSession.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/PresentedPose.hpp"
#include <array>
#include <cmath>
#include <chrono>
#include <fstream>
#include <iostream>
using namespace azurerender;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}

namespace {
void copyAnimationFixture(const std::filesystem::path& source, const std::filesystem::path& root) {
    // The authored test keys target the fixture rig. Leave per-user mounts and caches behind.
    std::filesystem::create_directories(root);
    std::filesystem::copy_file(source / "project.azureproject", root / "project.azureproject");
    std::filesystem::copy(source / "assets", root / "assets", std::filesystem::copy_options::recursive);
}

void writeCrossfadeFixture(const std::filesystem::path& assets) {
    using Json = nlohmann::json;
    // Shared keys at 0 and 1 second, followed by two tracks translating the hips.
    // The cycling clip moves X from 0 to 4 and the one-shot clip moves X from 8 to 16.
    const std::array<float, 14> samples{0, 1, 0, .9F, 0, 4, .9F, 0, 8, .9F, 0, 16, .9F, 0};
    {
        std::ofstream output(assets / "test-crossfade.bin", std::ios::binary);
        output.write(reinterpret_cast<const char*>(samples.data()), sizeof(samples));
        require(static_cast<bool>(output), "Write the authored animation keys");
    }

    const auto model = assets / "hero.gltf";
    Json gltf;
    {
        std::ifstream input(model);
        input >> gltf;
    }
    auto& buffers = gltf.at("buffers");
    const auto buffer = buffers.size();
    buffers.push_back({{"uri", "test-crossfade.bin"}, {"byteLength", sizeof(samples)}});
    auto& views = gltf.at("bufferViews");
    auto& accessors = gltf.at("accessors");
    const auto addAccessor = [&](std::size_t offset, std::size_t count, const char* type) {
        const auto view = views.size();
        const auto index = accessors.size();
        views.push_back({{"buffer", buffer}, {"byteOffset", offset * sizeof(float)},
                         {"byteLength", count * sizeof(float)}});
        accessors.push_back({{"bufferView", view}, {"componentType", 5126}, {"count", 2}, {"type", type}});
        return index;
    };
    const auto times = addAccessor(0, 2, "SCALAR");
    accessors.at(times)["min"] = {0};
    accessors.at(times)["max"] = {1};
    auto& clips = gltf.at("animations");
    clips = Json::array();
    for (const auto offset : {2, 8}) {
        const auto keys = addAccessor(offset, 6, "VEC3");
        clips.push_back({
            {"samplers", Json::array({{{"input", times}, {"output", keys}}})},
            {"channels", Json::array({{{"sampler", 0}, {"target", {{"node", 1}, {"path", "translation"}}}}})},
        });
    }
    std::ofstream modelFile(model);
    modelFile << gltf.dump();
    require(static_cast<bool>(modelFile), "Write the two authored clips");

    std::ofstream graph(assets / "locomotion.json");
    graph << R"({
        "schemaVersion":1,"initial":"idle","transitions":[],
        "states":[{"name":"idle","clip":0,"loop":true},{"name":"walk","clip":1,"loop":false}]
    })";
    require(static_cast<bool>(graph), "Write both animation loop modes");
}

void checkCrossfadeLoops(const std::filesystem::path& source, const std::filesystem::path& root) {
    copyAnimationFixture(source, root);
    writeCrossfadeFixture(root / "assets");
    auto context = EditorContext::openProject(root / "project.azureproject");
    EditorSession session(context);
    const auto rig = loadGltfAsset((root / "assets/hero.gltf").u8string());

    struct Case { const char* from; const char* to; bool previousLoop; float hipsX; };
    // At 1.25 seconds and 25% blend, the cycle samples 0.25 and the one-shot samples 1.0.
    const std::array cases{Case{"idle", "walk", true, 4.75F}, Case{"walk", "idle", false, 12.25F}};
    const auto matches = [](float actual, float expected) { return std::abs(actual - expected) <= 1e-5F; };
    std::string failures;
    for (const auto& test : cases) {
        require(static_cast<bool>(session.edit("animation.clear", {{"node", "hero"}})), "Clear the preview timeline");
        require(static_cast<bool>(session.edit("animation.seek", {{"node", "hero"}, {"previous", test.from},
                {"state", test.to}, {"time", 1.25}, {"crossfade", 5.0}})), "Seek past both clip ends during the fade");
        const auto frames = session.animations().frames();
        require(frames.size() == 1, "The authored crossfade must produce one render frame");
        const auto& frame = frames.front();
        require(frame.blend == .25F && frame.time == 1.25 && frame.previousTime == 1.25,
                "Both clip clocks must be past the original duration");
        const auto pose = samplePresentedAnimationPose(rig, frame);
        const auto lines = session.animations().skeletonLines(*context);
        require(!lines.empty() && lines.front().node == "hero", "Expected the authored rig's spine-to-hips line");
        const float rendered = pose.local.at(1).translation[0];
        const float skeleton = lines.front().to[0];
        std::cout << test.from << " -> " << test.to << ": expected " << test.hipsX
                  << ", render " << rendered << ", skeleton " << skeleton << '\n';
        if (frame.loop == test.previousLoop || frame.previousLoop != test.previousLoop ||
            !matches(rendered, test.hipsX) || !matches(skeleton, test.hipsX))
            failures += std::string(" Crossfade ") + test.from + " -> " + test.to + ".";
    }
    if (!failures.empty()) throw std::runtime_error("Wrong per-clip loop sampling:" + failures);
}

void checkOperatorLayerRestart(const std::filesystem::path& project) {
    constexpr double tick = 1.0 / 60.0;
    const auto near = [](double actual, double expected) { return std::abs(actual - expected) < 1e-8; };
    {
        EditorSession writer(EditorContext::openProject(project));
        require(static_cast<bool>(writer.edit("document.save")), "Save the authored operator and vent");
    }
    auto context = EditorContext::openProject(project);
    EditorSession editor(context);
    require(static_cast<bool>(editor.edit("animation.seek", {
        {"node", "operator"}, {"previous", "idle"}, {"state", "open"}, {"time", tick}
    })), "Seek the gesture through the production editor operation after reopening");
    const auto preview = editor.animations().frames().at(0);
    require(preview.clipLayers.size() == 2 && near(preview.clipLayers[0].time, tick),
            "Reopened seek must sample the gesture at the authored phase");

    require(static_cast<bool>(editor.edit("preview.play")), "Start the production scene preview");
    const auto frame = [&](const std::string& node) {
        const auto& frames = editor.presentation()->animations();
        const auto found = std::find_if(frames.begin(), frames.end(),
                                        [&](const auto& sample) { return sample.node == node; });
        require(found != frames.end() && editor.presentation()->errors().empty(), "Read a valid runtime pose");
        return *found;
    };
    const auto advance = [&](int frames) {
        for (int i = 0; i < frames; ++i) editor.advance(tick);
    };
    const auto request = [&](const char* action) {
        require(editor.game()->input().activate(action), "Send the project's bound input");
        advance(1);
    };
    advance(16);
    request("open-vent");
    const auto first = frame("operator");
    require(first.clip == 1 && near(first.clipLayers[0].time, preview.clipLayers[0].time) &&
            first.clipLayers[1].time > .25 && frame("vent").clip == 0,
            "Opening enters gesture phase zero and keeps the delayed vent cue");
    advance(8);
    const auto beforeDuplicate = frame("operator");
    request("open-vent");
    require(near(frame("operator").clipLayers[0].time, beforeDuplicate.clipLayers[0].time + tick),
            "A duplicate input during the same gesture preserves its phase");
    advance(16);
    require(frame("vent").clip == 1, "The original prop event track triggered the vent");
    advance(45);
    request("close-vent");
    advance(55);
    require(frame("vent").clip == 2, "The existing close route made the vent eligible to open again");
    request("open-vent");
    const auto repeated = frame("operator");
    require(repeated.clip == 1 && near(repeated.clipLayers[0].time, first.clipLayers[0].time) &&
            repeated.clipLayers[1].time > first.clipLayers[1].time + 1,
            "Reopening repeats the gesture phase and retains the companion clock");
    const auto rig = loadGltfAsset((project.parent_path() / "assets/operator.gltf").u8string());
    const auto gesture = [&](const NodeAnimationFrame& sample) {
        return samplePresentedAnimationPose(rig, sample).local.at(2).rotation;
    };
    require(gesture(preview) == gesture(first) && gesture(first) == gesture(repeated),
            "Editor seek and both runtime entries must render the same gesture pose");
    require(static_cast<bool>(editor.edit("preview.stop")), "Stop the production preview");
    std::cout << "Cold save, seek and two vent entries share phase " << repeated.clipLayers[0].time
              << "; companion clock " << first.clipLayers[1].time << " -> " << repeated.clipLayers[1].time << '\n';
}
}
int main(int argc,char** argv){try{
    if (argc == 3 && std::string(argv[1]) == "--layer-operator") {
        checkOperatorLayerRestart(argv[2]);
        return 0;
    }
    if(argc!=2)return 2;
    const auto root=std::filesystem::temp_directory_path()/("azure-animation-authoring-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    copyAnimationFixture(argv[1], root);
    checkCrossfadeLoops(argv[1], root / "crossfade");
    auto context=EditorContext::openProject(root/"project.azureproject");EditorSession session(context);
    const auto document=context->documentContent();
    require(static_cast<bool>(session.edit("animation.seek",{{"node","hero"},{"state","walk"},{"time",.25}})),"Seek a configured skeleton without altering its component");
    require(static_cast<bool>(session.edit("animation.seek",{{"node","guide"},{"state","idle"},{"time",.5}})),"Second skeleton has an independent timeline");
    require(static_cast<bool>(session.edit("animation.play",{{"node","hero"}})),"Play first skeleton");
    session.advance(.1);
    auto report=session.edit("animation.describe");require(static_cast<bool>(report),"Timeline can be queried");
    const auto tracks=report.value;
    require(tracks.at("hero").at("time").get<double>()>.34&&tracks.at("guide").at("time")==.5,"Only playing skeleton advances");
    require(static_cast<bool>(session.edit("node.select",{{"id","guide"}})),"Switch selected object");
    require(session.edit("animation.describe").value.at("hero").at("playing")==true,"Selection preserves other timeline");
    require(static_cast<bool>(session.edit("animation.pause",{{"node","hero"}})),"Pause first skeleton");session.advance(.2);
    require(session.edit("animation.describe").value.at("hero").at("time")==tracks.at("hero").at("time"),"Pause preserves exact time");
    require(!session.edit("animation.seek",{{"node","hero"},{"state","missing"},{"time",1}}),"Illegal state is rejected");
    require(session.edit("animation.describe").value.at("hero").at("time")==tracks.at("hero").at("time"),"Failed seek preserves track");
    require(!session.edit("animation.seek",{{"node","hero"},{"time",-1}}),"Negative time is rejected");
    require(context->documentContent()==document&&!context->dirty()&&context->undoCount()==0,"Animation controls are transient");
    require(static_cast<bool>(session.edit("node.select",{{"id","hero"}})),"Return to first object");
    require(session.edit("animation.describe").value.size()==2,"Switching restores both independent tracks");
    require(static_cast<bool>(session.edit("animation.clear",{{"node","guide"}})),"Clear one track");
    require(session.edit("animation.describe").value.size()==1,"Clear releases only the selected track");
    require(static_cast<bool>(session.edit("animation.configure",{{"node","hero"},{"speed",2.},{"loop",false}})),"Preview speed and loop belong to each timeline");
    require(static_cast<bool>(session.edit("animation.seek",{{"node","hero"},{"time",0}})),"Restart configured track");
    require(static_cast<bool>(session.edit("animation.play",{{"node","hero"}})),"Start accelerated preview");session.advance(.1);
    require(std::abs(session.edit("animation.describe").value.at("hero").at("time").get<double>()-.2)<1e-6,"Playback rate changes elapsed clip time");
    const auto lines=session.animations().skeletonLines(*context);require(!lines.empty(),"Skeleton preview uses actual sampled joints");
    for(const auto& line:lines)require(line.node=="hero","Skeleton helpers identify the owning timeline");
    session.advance(20);require(!session.edit("animation.describe").value.at("hero").at("playing").get<bool>(),"Nonloop preview stops at measured clip duration");
    require(!session.edit("animation.configure",{{"node","hero"},{"speed",0.},{"loop",true}}),"Zero playback speed rejects without changing track");
    require(context->documentContent()==document&&!context->dirty(),"Playback settings and skeleton helpers preserve authored content");
    context->assets().refresh();session.advance(0);
    require(session.edit("animation.describe").value.empty(),"Refreshing source assets invalidates stale skeleton tracks");
    require(static_cast<bool>(session.edit("animation.play",{{"node","hero"}})),"A refreshed binding creates a new preview track");
    require(static_cast<bool>(session.edit("component.field",{{"type","azure.animator"},{"field","state"},{"value","walk"}})),"Rebind initial state using validated component metadata");
    session.advance(0);require(session.edit("animation.describe").value.empty(),"Content edits invalidate preview bindings before rendering");
    const auto model=std::find_if(context->scene().resources.begin(),context->scene().resources.end(),[&](const auto& r){return r.id==context->selectedNode()->resourceId;});
    require(model!=context->scene().resources.end(),"Expression fixture has a model");
    const auto asset=loadGltfAsset(model->path.u8string());ExpressionPose neutral;neutral.id="neutral-fixture";neutral.skeletonFingerprint=expressionSkeletonFingerprint(asset);
    auto preset=expressionPoseToJson(neutral);
    preset["schemaVersion"] = 3;
    preset["boneLayers"] = nlohmann::json::parse(R"([
        {"id":"look","weight":0.5,"bones":[{"path":"hips/spine/head","translation":[0,0.01,0]}]}
    ])");
    require(static_cast<bool>(session.edit("history.end-edit")),"Close initial field edit");
    require(static_cast<bool>(session.edit("animation.expression.apply",{{"preset",preset},{"weight",.5}})),"Apply validated neutral expression through production operation");
    const auto expression=context->componentData("hero","azure.animator").at("expression");
    require(!expression.get<std::string>().empty(),"Expression persists in component");
    require(static_cast<bool>(session.edit("history.end-edit")),"Close expression transaction");
    require(static_cast<bool>(session.edit("history.undo")),"Undo expression");
    require(context->componentData("hero","azure.animator").value("expression",std::string()).empty(),"Undo restores neutral configuration");
    require(static_cast<bool>(session.edit("history.redo")),"Redo expression");
    require(context->componentData("hero","azure.animator").at("expression")==expression,"Redo restores preset");
    require(static_cast<bool>(session.edit("document.save")),"Save expression configuration");
    auto reopened=EditorContext::openProject(root/"project.azureproject");
    require(reopened->componentData("hero","azure.animator").at("expression")==expression,"Reopen retains expression preset");
    require(static_cast<bool>(session.edit("preview.play")),"Enter Play with expression");
    require(static_cast<bool>(session.edit("preview.stop")),"Stop expression preview");
    require(context->componentData("hero","azure.animator").at("expression")==expression,"Play Stop preserves authored expression");
    auto invalid=preset;invalid["schemaVersion"]=9;
    const auto beforeInvalid=context->documentContent();
    require(!session.edit("animation.expression.apply",{{"preset",invalid}}),"Unknown preset schema rejected");
    require(context->documentContent()==beforeInvalid,"Rejected expression keeps document unchanged");
    std::filesystem::remove_all(root);std::cout<<"Independent skeleton timelines and expression authoring passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

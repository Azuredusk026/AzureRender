#include "runtime/AnimationStateMachine.hpp"
#include "runtime/AudioRuntime.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/Level.hpp"
#include "scene/SceneDescription.hpp"
#include "animation/PresentedPose.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
void check(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}

namespace {
const auto layeredGraph = nlohmann::json::parse(R"({
    "schemaVersion":5,"initial":"idle","transitions":[],
    "states":[{"name":"idle","clip":0},{"name":"move","clip":1}],
    "clipLayers":[{"id":"upper","clip":1,"weight":0.5,"rate":2,"loop":false,
                   "bones":["root/arm"]}]
})");

using EventJson = nlohmann::json;

EventJson sourceCue(double at, int ordinal, const char* name) {
    return {{"seconds", at}, {"sourceSeconds", at}, {"source", "demo-original"}, {"ordinal", ordinal},
            {"name", name}, {"intParameter", 7}, {"floatParameter", .25}, {"data", "fixture"},
            {"objectReferenceParameter", {{"fileID", 0}}}, {"messageOptions", 0}};
}

void checkAnimationEvents() {
    const auto events = EventJson::array({sourceCue(0, 0, "begin"), sourceCue(.5, 1, "first"),
                                          sourceCue(.5, 2, "second"), sourceCue(2, 3, "end")});
    EventJson graph = {{"schemaVersion", 3}, {"initial", "loop"}, {"transitions", EventJson::array()},
        {"timeline", EventJson::array()},
        {"states", EventJson::array({{{"name","loop"},{"clip",0},{"loop",true}}})},
        {"eventTracks", EventJson::array({{{"clip",0},{"duration",2},{"events",events}}})}};
    auto machine = AnimationStateMachine::parse(graph);
    const auto expect = [&](std::initializer_list<const char*> names) {
        const auto observed = machine.takeEvents();
        check(observed.size() == names.size(), "Expected exact animation event count");
        std::size_t index = 0;
        for (const auto name : names)
            check(observed[index++][0] == name, "Animation event source order changed");
        check(machine.takeEvents().empty(), "Drained cues must not repeat");
    };
    machine.advance(0);
    expect({"begin"});
    machine.advance(.5, .5);
    expect({});
    machine.advance(.5, .5);
    expect({"first","second"});
    machine.advance(1.5);
    expect({"end","begin"});
    machine.advance(0);
    expect({});
    machine.advance(.25, 2);
    expect({"first","second"});

    graph["states"][0]["loop"] = false;
    graph["states"].push_back({{"name","target"},{"clip",1},{"loop",false}});
    graph["timeline"].push_back({{"from","loop"},{"to","target"},{"afterSeconds",.5},{"startSeconds",.25}});
    graph["eventTracks"].push_back({{"clip",1},{"duration",1},{"events", EventJson::array(
        {sourceCue(.125,0,"skipped"), sourceCue(.25,1,"arrival"), sourceCue(.5,2,"next")})}});
    machine = AnimationStateMachine::parse(graph);
    machine.advance(.75);
    expect({"begin","first","second","arrival","next"});
    graph["eventTracks"][0]["events"][2]["ordinal"] = 1;
    bool failed = false;
    try { static_cast<void>(AnimationStateMachine::parse(graph)); }
    catch (const std::invalid_argument&) { failed = true; }
    check(failed, "An event source order must be strictly increasing");
}

void checkOriginalEventTracks(const char* file) {
    std::ifstream stream(file);
    const auto document = EventJson::parse(stream);
    std::size_t total = 0, zero = 0, simultaneous = 0;
    for (const auto& track : document.at("eventTracks")) {
        auto machine = AnimationStateMachine::parse({
            {"schemaVersion",1},{"initial","source"},{"transitions",EventJson::array()},
            {"states",EventJson::array({{{"name","source"},{"clip",track.at("clip")},{"loop",false}}})},
            {"eventTracks",EventJson::array({track})}
        });
        machine.advance(track.at("duration").get<double>());
        const auto observed = machine.takeEvents();
        const auto& expected = track.at("events");
        check(observed.size() == expected.size(), "Original animation event count changed");
        double previous = -1;
        for (std::size_t index = 0; index < observed.size(); ++index) {
            const auto& out = observed[index];
            const auto& in = expected[index];
            const auto& data = in.at("data");
            check(out[0] == in.at("name") && out[1] == in.at("source") && out[2] == in.at("ordinal") &&
                  out[3] == in.at("sourceSeconds") && out[4] == in.at("intParameter") &&
                  out[5] == in.at("floatParameter") && out[6] == (data.is_null() ? EventJson("") : data) &&
                  out[7] == data.is_string() && EventJson::parse(out[8].get<std::string>()) == in.at("objectReferenceParameter") &&
                  out[9] == in.at("messageOptions") && out[12] == in.at("seconds") && out[13] == track.at("clip"),
                  "An original animation event payload changed");
            const auto time = out[3].get<double>();
            zero += time == 0;
            simultaneous += time == previous;
            previous = time;
        }
        machine.advance(0);
        check(machine.takeEvents().empty(), "Original one-shot animation events must not repeat");
        total += observed.size();
    }
    check(total == 491 && zero == 83 && simultaneous == 2, "The loaded source event census changed");
    std::cout << "ORIGINAL_EVENT_TRACKS " << document.at("eventTracks").size() << " " << total << " "
              << zero << " " << simultaneous << '\n';
}

void checkLayeredGraph() {
    auto machine = AnimationStateMachine::parse(layeredGraph);
    check(machine.state() == "idle", "A layered graph must retain its base initial state");
    machine.advance(.25);
    machine.select("move", .5);
    machine.advance(.125, 0);
    check(machine.time() == 0 && machine.clipLayers().at(0).time == .75 &&
          !machine.clipLayers()[0].layer->loop,
          "The independent clip clock continues across a base fade and base-rate pause");
    check(machine.clipLayers()[0].layer->blendMode == AnimationClipLayerBlend::Override,
          "Existing named layers use override blending by default");
    machine.advance(0);
    check(machine.clipLayers()[0].time == .75, "Clock stays still while presentation time is paused");
    auto duplicate = layeredGraph;
    duplicate["clipLayers"].push_back(duplicate["clipLayers"][0]);
    bool rejected = false;
    try { static_cast<void>(AnimationStateMachine::parse(duplicate)); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "Layer identifiers must be unique");
    duplicate = layeredGraph;
    duplicate["schemaVersion"] = 1;
    rejected = false;
    try { static_cast<void>(AnimationStateMachine::parse(duplicate)); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "Older graph schemas must reject clip layer declarations");

    auto additive = layeredGraph;
    auto& layer = additive["clipLayers"][0];
    layer["blendMode"] = "additive";
    layer["referenceSeconds"] = .25;
    const auto parsed = AnimationStateMachine::parse(additive);
    check(parsed.clipLayers()[0].layer->blendMode == AnimationClipLayerBlend::Additive &&
          parsed.clipLayers()[0].layer->referenceSeconds == .25F,
          "The named additive layer keeps its authored clip reference");
    const auto mustReject = [&](const char* reason) {
        bool invalid = false;
        try { static_cast<void>(AnimationStateMachine::parse(additive)); }
        catch (const std::invalid_argument&) { invalid = true; }
        check(invalid, reason);
    };
    layer["referenceSeconds"] = -.25;
    mustReject("Reference times must be nonnegative");
    layer["referenceSeconds"] = .25;
    layer["blendMode"] = "override";
    mustReject("A reference frame requires additive blending");
    layer["blendMode"] = "unknown";
    mustReject("Unknown blend modes must fail graph validation");
}

void checkLayerRestart() {
    auto graph = layeredGraph;
    graph["states"].push_back({{"name", "park"}, {"clip", 0}});
    graph["timeline"] = nlohmann::json::array({
        {{"from", "idle"}, {"to", "move"}, {"afterSeconds", .5}, {"blendSeconds", .25}}
    });
    graph["clipLayers"][0]["restartOn"] = {"move"};
    graph["clipLayers"].push_back({{"id", "continuous"}, {"clip", 0}, {"rate", .5},
                                 {"bones", {"root"}}});
    auto machine = AnimationStateMachine::parse(graph);
    machine.advance(.625);
    check(machine.state() == "move" && machine.time() == .125 &&
          machine.clipLayers()[0].time == .25 && machine.clipLayers()[1].time == .3125,
          "Layer restart uses only the wall time after actual state entry");
    auto split = AnimationStateMachine::parse(graph);
    split.advance(.375);
    split.advance(.25);
    check(split.clipLayers()[0].time == machine.clipLayers()[0].time &&
          split.clipLayers()[1].time == machine.clipLayers()[1].time,
          "Crossing the entry in separate updates preserves both phases");
    machine.select("move");
    machine.advance(0, 0);
    check(machine.clipLayers()[0].time == .25 && machine.clipLayers()[1].time == .3125,
          "A repeated state request and presentation pause preserve the current phases");
    machine.select("park", .25);
    machine.advance(.125);
    check(machine.state() == "park" && machine.clipLayers()[0].time == .5,
          "Entering an unrelated state keeps the running layer phase");
    machine.select("move");
    check(machine.state() == "park" && machine.clipLayers()[0].time == .5,
          "A queued request leaves the layer running until the transition commits");
    machine.advance(.3125, 0);
    check(machine.state() == "move" && machine.time() == 0 &&
          machine.clipLayers()[0].time == .125 && machine.clipLayers()[1].time == .53125,
          "Reentry resets the selected layer and its wall clock remains independent of the base rate");

    for (const auto& invalid : {nlohmann::json("move"), nlohmann::json{"missing"},
                                nlohmann::json{"move", "move"}, nlohmann::json{7}}) {
        graph["clipLayers"][0]["restartOn"] = invalid;
        bool rejected = false;
        try { static_cast<void>(AnimationStateMachine::parse(graph)); }
        catch (const std::invalid_argument&) { rejected = true; }
        check(rejected, "Layer restart entries must name distinct declared states");
    }
    std::cout << "Named layer restart uses actual state entry and preserves the independent clock\n";
}

// A generated project supplies its own rig, clips and controller. The fixture
// must share one boolean or trigger edge across five layers with a 200 ms fade.
void checkLayeredProject(const char* projectFile, const std::string& actor, const std::string& input) {
    const auto project = Project::load(std::filesystem::u8path(projectFile));
    AssetDatabase assets(project);
    assets.refresh();
    const auto level = Level::load(assets.resolveReference(project.startupScene), assets);
    auto scene = level.scene.renderDescription();
    RuntimeLifecycle runtime;
    runtime.replaceScene(level.scene, [&](auto& candidate) {
        for (const auto& [node, components] : level.components)
            installComponents(candidate.world(),candidate.entity(node),components);
    });
    runtime.start();
    PhysicsWorld physics;
    PresentationRuntime presentation(runtime, assets, false);
    const auto update = [&](double seconds) {
        presentation.update(seconds);
        presentation.updateCharacterPose(scene,physics,seconds);
        for (const auto& frame : presentation.animations())
            if (frame.node == actor) return frame;
        if (!presentation.errors().empty()) throw std::runtime_error(presentation.errors().back());
        throw std::runtime_error("Expected a layered animator");
    };
    const auto rest = update(0);
    check(rest.inertialPose && rest.clipLayers.size() >= 4, "Expected at least five active graph layers");
    presentation.setAnimationParameters(runtime.entity(actor), {{input,true}});
    const auto mid = update(.1);
    const auto half = [](const auto& samples) {
        return samples.size() == 2 && std::abs(samples[0].weight - .5F) < 1e-5F &&
               std::abs(samples[1].weight - .5F) < 1e-5F;
    };
    check(half(mid.samples), "Base parameter edge did not crossfade");
    for (std::size_t i = 0; i < mid.clipLayers.size(); ++i)
        check(mid.clipLayers[i].state != rest.clipLayers.at(i).state && half(mid.clipLayers[i].samples),
              "Shared parameter did not drive every subgraph");
    const auto node = std::find_if(scene.nodes.begin(),scene.nodes.end(),[&](const auto& n){ return n.id == actor; });
    check(node != scene.nodes.end(),"Missing model node");
    const auto model = std::find_if(scene.resources.begin(),scene.resources.end(),
        [&](const auto& resource){ return resource.id == node->resourceId; });
    check(model != scene.resources.end(),"Missing model binding");
    const auto path = std::filesystem::u8path(model->path);
    model->path = (path.parent_path() / "." / path.filename()).u8string();
    const auto end = update(.4);
    check(presentation.errors().empty() && end.inertialPose && end.samples.size() == 1 &&
          end.clipLayers[0].layer != mid.clipLayers[0].layer, "Mesh rebind failed to refresh the sampled mask");
    const auto& before = *rest.inertialPose;
    const auto& after = *end.inertialPose;
    check(before.morphWeights != after.morphWeights && before.nodeWorldMatrices != after.nodeWorldMatrices,
          "Expected concurrent transform and morph motion");
    const auto id = node->resourceId;
    node->resourceId.clear();
    presentation.update(0);
    presentation.updateCharacterPose(scene,physics,0);
    check(!presentation.errors().empty() && std::none_of(presentation.animations().begin(),presentation.animations().end(),
          [&](const auto& frame){return frame.node == actor;}),"A stale pose survived a broken model binding");
    node->resourceId = id;
    const auto restored = update(0);
    check(restored.inertialPose && restored.inertialPose->morphWeights == after.morphWeights,
          "Restored binding must preserve playback");
    std::cout << "Graph layers=" << end.clipLayers.size()+1 << " half-fade=0.5, transform, morph, rebind and recovery passed\n";
}

// test_layered_presentation.py supplies two skins with different morph tracks
// and one articulated Hinge. Inspect the actual poses published to rendering.
void checkLayeredRig(const char* projectFile, const std::vector<std::string>& subjects = {},
                     const std::string& input = "LookScale", const std::string& layerId = "Needle") {
    const auto project = Project::load(std::filesystem::u8path(projectFile));
    AssetDatabase assets(project);
    assets.refresh();
    const auto level = Level::load(assets.resolveReference(project.startupScene), assets);
    auto scene = level.scene.renderDescription();
    RuntimeLifecycle runtime;
    runtime.replaceScene(level.scene, [&](auto& candidate) {
        for (const auto& [node, components] : level.components)
            installComponents(candidate.world(), candidate.entity(node), components);
    });
    runtime.start();
    PhysicsWorld physics;
    PresentationRuntime presentation(runtime, assets, false);
    const auto frame = [&](const std::string& id) -> const NodeAnimationFrame& {
        for (const auto& f : presentation.animations()) if (f.node == id) return f;
        if (!presentation.errors().empty()) throw std::runtime_error(presentation.errors().back());
        throw std::runtime_error("Missing skin: " + id);
    };
    const auto near = [](double a, double b, const char* reason) {
        if (!(std::abs(a-b) < 1e-5)) throw std::runtime_error(
            std::string(reason) + ": " + std::to_string(a) + " expected " + std::to_string(b));
    };
    const auto tick = [&](double seconds) {
        presentation.update(seconds);
        presentation.updateCharacterPose(scene, physics, seconds);
    };
    // The public rig and larger imported characters share this production input path.
    const auto ids = subjects.empty() ? std::vector<std::string>{"mesh-71", "mesh-81"} : subjects;
    std::vector<ecs::Entity> skins;
    for (const auto& id : ids) skins.push_back(runtime.entity(id));
    const auto set = [&](const nlohmann::json& values) { presentation.setLinkedAnimationParameters(skins, values); };
    const auto synchronized = [&](const auto& left, const auto& right) {
        check(!left.empty() && left.size() == right.size(), "Mismatched active sample counts");
        double weight = 0;
        for (std::size_t i = 0; i < left.size(); ++i) {
            check(left[i].clip == right[i].clip && left[i].loop == right[i].loop, "Mismatched clips");
            near(left[i].time, right[i].time, "Clocks diverged");
            near(left[i].weight, right[i].weight, "Fades diverged");
            weight += left[i].weight;
        }
        near(weight, 1, "Unnormalized samples");
    };
    const auto compareLayers = [&](const NodeAnimationFrame& left, const NodeAnimationFrame& right) {
        synchronized(left.samples, right.samples);
        for (std::size_t i = 0; i < 4; ++i) {
            const auto& l = left.clipLayers[i];
            const auto& r = right.clipLayers[i];
            check(l.layer->id == r.layer->id && l.state == r.state && l.generation == r.generation, "Subgraph states diverged");
            synchronized(l.samples, r.samples);
        }
    };
    const auto scrub = [&](double value, bool write = true) {
        if (write) set({{input, value}});
        tick(0);
        std::vector<NodeAnimationFrame> poses;
        for (const auto& id : ids) {
            const auto& f = frame(id);
            check(f.inertialPose && f.clipLayers.size() == 4, "Expected five layers and a pose on each skin");
            const auto it = std::find_if(f.clipLayers.begin(), f.clipLayers.end(),
                [&](const auto& layer) { return layer.layer->id == layerId; });
            check(it != f.clipLayers.end() && it->samples.size() == 1, "Missing keyed layer");
            const auto& sample = it->samples.front();
            check(sample.duration > 0, "Missing keyed clip duration");
            near(sample.time, value * sample.duration, "Linked scrub time");
            if (!poses.empty()) {
                near(f.time, poses.front().time, "Base clocks diverged");
                compareLayers(f, poses.front());
            }
            poses.push_back(f);
        }
        return poses;
    };
    const auto start = scrub(0);
    const auto middle = scrub(.5);
    auto originalResources = scene.resources;
    for (const auto& id : ids) {
        const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(), [&](const auto& n){return n.id == id;});
        check(node != scene.nodes.end(), "Missing linked node");
        auto model = std::find_if(scene.resources.begin(), scene.resources.end(),
            [&](const auto& resource){return resource.id == node->resourceId;});
        check(model != scene.resources.end(), "Missing linked resource");
        const auto path = std::filesystem::u8path(model->path);
        model->path = (path.parent_path() / "." / path.filename()).u8string();
    }
    const auto reloaded = scrub(.5, false);
    for (std::size_t i = 0; i < skins.size(); ++i) {
        compareLayers(middle[i], reloaded[i]);
        const auto& pose = *middle[i].inertialPose;
        const auto& after = *reloaded[i].inertialPose;
        check(middle[i].clipLayers.front().layer != reloaded[i].clipLayers.front().layer &&
              pose.nodeWorldMatrices == after.nodeWorldMatrices && pose.morphWeights == after.morphWeights,
              "Rebinding a playing skin changed its zero-delta pose");
    }
    scene.resources.swap(originalResources);
    scrub(.5, false);
    const auto end = scrub(1);
    const auto back = scrub(0);
    std::size_t changed = 0;
    for (std::size_t i = 0; i < skins.size(); ++i) {
        const auto& before = *start[i].inertialPose;
        const auto same = [&](const auto& f) {
            return before.morphWeights == f.inertialPose->morphWeights &&
                   before.nodeWorldMatrices == f.inertialPose->nodeWorldMatrices;
        };
        near(start[i].time, end[i].time, "A zero delta scrub advanced a base clock");
        check(same(back[i]), "Reversing a scrub must restore the original pose");
        if (!same(end[i]) || !same(middle[i])) ++changed;
        if (subjects.empty()) continue;
        // Report changed channels so a source curve can independently check the native samples.
        for (std::size_t node = 0; node < before.morphWeights.size(); ++node) {
            const auto& weights = before.morphWeights[node];
            for (std::size_t target = 0; target < weights.size(); ++target) {
                const float mid = middle[i].inertialPose->morphWeights.at(node).at(target);
                const float last = end[i].inertialPose->morphWeights.at(node).at(target);
                if (weights[target] != mid || weights[target] != last)
                    std::cout << "Morph " << ids[i] << ' ' << node << ' ' << target << ' '
                              << weights[target] << ' ' << mid << ' ' << last << '\n';
            }
        }
    }
    check(changed && presentation.errors().empty(), "Scrubbing had no visible pose effect");
    std::cout << "Linked scrub at delta=0: skins=" << skins.size() << " changed=" << changed << " restored="
              << back.size() << " rebound=" << reloaded.size() << '\n';
    if (!subjects.empty()) return;
    const auto update = [&](double seconds) {
        tick(seconds);
        const auto& left = frame("mesh-71");
        const auto& right = frame("mesh-81");
        check(left.inertialPose && right.inertialPose && left.clipLayers.size() == 4 &&
              right.clipLayers.size() == 4, "Expected five layers on each skin");
        compareLayers(left, right);
        near(left.inertialPose->local.at(1).translation[1], right.inertialPose->local.at(1).translation[1],
             "Shared hinge transforms differ");
    };
    update(0);
    set({{"LookScale", .5}});
    update(0);
    const auto& left = frame("mesh-71");
    near(left.samples.front().time, 0, "Scrubbing advanced the base clock");
    for (const auto& layer : left.clipLayers) near(layer.samples.front().time, 1, "Scrub did not reach layer");
    // The two override weights on Hinge/Left yield .44, the additives add
    // .13. Right uses a .25 mask instead and receives .37 + .10.
    near(left.inertialPose->local.at(1).translation[1], .57, "Masked joint at zero delta");
    near(left.inertialPose->morphWeights.at(2).at(0), .1425, "Left shape at zero delta");
    near(frame("mesh-81").inertialPose->morphWeights.at(3).at(0), .188, "Right shape at zero delta");
    bool refused = false;
    try {
        presentation.setLinkedAnimationParameters({skins.front(), ecs::kInvalidEntity}, {{"LookScale", .9}});
    } catch (const std::invalid_argument&) { refused = true; }
    check(refused, "Missing linked animator must reject the whole input");
    update(0);
    near(frame("mesh-71").clipLayers[0].samples.front().time, 1, "Partially updated linked animators");
    set({{"lift", true}});
    update(.2);
    const auto mid = frame("mesh-71");
    near(mid.samples.at(1).weight, .5, "Base half fade");
    for (const auto& layer : mid.clipLayers) {
        near(layer.samples.at(1).weight, .5, "Layer half fade");
        near(layer.samples.front().time, 1, "Outgoing scrub drifted during fade");
    }
    set({{"lift", false}});
    update(0);
    check(mid.inertialPose->morphWeights == frame("mesh-71").inertialPose->morphWeights,
          "Interruption changed the visible pose without elapsed time");
    set({{"LookScale", .75}});
    update(.1);
    const auto interrupted = frame("mesh-71");
    for (const auto& layer : interrupted.clipLayers) {
        check(layer.state == "hold" && layer.generation > mid.clipLayers[0].generation &&
              layer.interruptionSeconds > 0, "Expected an interrupted transition");
        near(layer.samples.front().time, 1.5, "Interrupted sample failed to follow input");
        near(layer.samples.at(1).weight, .375, "Lost interrupted source weight");
    }
    auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(), [](const auto& n){return n.id == "mesh-71";});
    check(node != scene.nodes.end(), "Missing left node");
    const auto original = node->resourceId;
    node->resourceId = "mesh-81"; // Incompatible renderer-local morph mask.
    presentation.update(.05);
    presentation.updateCharacterPose(scene, physics, .05);
    check(!presentation.errors().empty() && presentation.animations().size() == 1 &&
          frame("mesh-81").inertialPose, "A rejected binding must only withdraw its own frame");
    node->resourceId = original;
    auto detached = scene;
    detached.nodes.erase(detached.nodes.begin() + (node - scene.nodes.begin()));
    presentation.update(.05);
    presentation.updateCharacterPose(detached, physics, .05);
    check(presentation.animations().size() == 1 && frame("mesh-81").inertialPose,
          "A missing node must only withdraw its own frame");
    update(0);
    near(frame("mesh-71").samples.back().weight, .5, "Restoring a binding restarted the fade");
    update(.3);
    check(frame("mesh-71").samples.size() == 1, "Interrupted transition failed to settle");
    for (const auto& layer : frame("mesh-71").clipLayers)
        check(layer.samples.size() == 1 && layer.state == "hold", "Subgraph did not recover");
    auto model = std::find_if(scene.resources.begin(), scene.resources.end(),
        [&](const auto& resource){return resource.id == original;});
    check(model != scene.resources.end(), "Missing left resource");
    const auto settled = frame("mesh-71");
    const auto path = std::filesystem::u8path(model->path);
    model->path = (path.parent_path() / "." / path.filename()).u8string();
    update(0);
    const auto& rebound = frame("mesh-71");
    check(rebound.clipLayers.front().layer != settled.clipLayers.front().layer &&
          rebound.inertialPose->morphWeights == settled.inertialPose->morphWeights &&
          rebound.inertialPose->nodeWorldMatrices == settled.inertialPose->nodeWorldMatrices,
          "Rebinding a valid mesh must reconstruct masks and preserve the pose");
    presentation.update(0);
    presentation.updateCharacterPose(detached, physics, 0);
    check(presentation.animations().size() == 1 && frame("mesh-81").inertialPose,
          "A detached skin must not publish a stale frame");
    update(0);
    check(frame("mesh-71").inertialPose->morphWeights == settled.inertialPose->morphWeights,
          "Restoring a detached skin must preserve its keyed pose");
    std::cout << "Two skins, five layers: hinge=0.57 morphs=0.1425/0.188, half fade, interruption, isolation and rebind passed\n";
}

void checkRoomLayer(const char* projectFile) {
    const auto project = Project::load(projectFile);
    AssetDatabase assets(project);
    assets.refresh();
    const auto room = Level::load(assets.resolveReference("assets:/room.azurelevel"), assets);
    RuntimeLifecycle runtime;
    runtime.replaceScene(room.scene, [&](auto& candidate) {
        for (const auto& [node, components] : room.components)
            installComponents(candidate.world(), candidate.entity(node), components);
    });
    runtime.start();
    constexpr auto actor = "room-layered-character";
    PresentationRuntime presentation(runtime, assets, false);
    presentation.update(.25);
    const auto current = [&]() -> const NodeAnimationFrame& {
        check(presentation.errors().empty(), "Official Room should have no presentation errors");
        const auto found = std::find_if(presentation.animations().begin(), presentation.animations().end(),
                                        [&](const auto& frame) { return frame.node == actor; });
        check(found != presentation.animations().end(), "Official Room must present its layered actor");
        return *found;
    };
    const auto& first = current();
    check(first.clipLayers.size() == 2 && first.clip == 0, "Room starts with the base and two named overlays");
    const auto firstTime = first.clipLayers[1].time;
    const auto resource = std::find_if(room.scene.resources.begin(), room.scene.resources.end(),
                                       [&](const auto& item) { return item.id == actor; });
    check(resource != room.scene.resources.end(), "Room layer checks use the actual level model");
    const auto model = loadGltfAsset(resource->path.u8string());
    const auto atPose = [&](const NodeAnimationFrame& sample) {
        const auto base = sampleAnimationPose(model, sample.clip, static_cast<float>(sample.time), sample.loop);
        const auto pose = samplePresentedAnimationPose(model, sample);
        check(pose.local[1].translation == base.local[1].translation && pose.local[7].rotation == base.local[7].rotation,
              "Room overlays preserve the hips and the gesturing arm's local rotation");
        check(pose.local[4].rotation != base.local[4].rotation, "Room override layer affects the selected arm");
        check(sample.clipLayers[1].layer->blendMode == AnimationClipLayerBlend::Additive &&
              pose.local[2].rotation != base.local[2].rotation && pose.local[3].rotation != base.local[3].rotation,
              "Room adds breathing on the chest and head while the base gesture is sampled");
    };
    atPose(first);
    auto& animator = *runtime.world().tryGet<game::Animator>(runtime.entity(actor));
    animator.state = "reach-window";
    presentation.update(.125);
    check(current().clip == 2 && current().clipLayers[1].time == firstTime + .125,
          "Room opening continues the additive layer clock");
    atPose(current());
    animator.state = "draw-window-shut";
    presentation.update(.125);
    check(current().clip == 3 && current().clipLayers[1].time == firstTime + .25,
          "Room closing continues the additive layer clock");
    atPose(current());
    std::cout << "Official Room additive layer: " << current().clipLayers[1].layer->id
              << " continues through both window gestures, " << firstTime << " -> "
              << current().clipLayers[1].time << '\n';
}

void checkReversibleClock() {
    const auto graph = nlohmann::json::parse(R"({
        "schemaVersion":1,"initial":"rest","transitions":[],
        "states":[{"name":"rest","clip":0},{"name":"extend","clip":1,"loop":false},
                  {"name":"retract","clip":2,"loop":false}]
    })");
    auto machine = AnimationStateMachine::parse(graph);
    machine.select("extend", .25);
    machine.advance(.0625, 2);
    machine.select("retract", .125);
    machine.select("extend", .25);
    auto cancelled = machine;
    cancelled.advance(.25, 2);
    check(cancelled.state() == "extend" && cancelled.time() == .625 && cancelled.blend() == 1,
          "Selecting the current state must discard a queued reversal without resetting time");
    machine.select("retract", .125);
    auto split = machine;

    machine.advance(.21875, 2);
    split.advance(.1875, 2);
    check(split.state() == "retract" && split.time() == 0 && split.blend() == 0,
          "The reversal must begin at the previous fade boundary");
    split.advance(.03125, 2);
    check(machine.state() == split.state() && machine.time() == split.time() &&
          machine.previousTime() == split.previousTime() && machine.blend() == split.blend() &&
          machine.clip() == 2 && machine.previousClip() == 1 &&
          machine.time() == .0625 && machine.previousTime() == .5625 && machine.blend() == .25F,
          "Queued reversal must consume the residual frame time");
    std::cout << "Reversal 2x: source=" << machine.previousTime()
              << " target=" << machine.time() << " blend=" << machine.blend() << '\n';

    machine.select("extend", .25);
    machine.select("retract", .125);
    machine.select("extend", .25);
    split = machine;
    machine.advance(.125, 0);
    split.advance(.09375, 0);
    split.advance(.03125, 0);
    check(machine.state() == split.state() && machine.time() == split.time() &&
          machine.previousTime() == split.previousTime() && machine.blend() == split.blend() &&
          machine.clip() == 1 && machine.previousClip() == 2 &&
          machine.time() == 0 && machine.previousTime() == .0625 && machine.blend() == .125F,
          "Repeated reversal must preserve paused clip clocks and advance the new fade");
    std::cout << "Reversal 0x: source=" << machine.previousTime()
              << " target=" << machine.time() << " blend=" << machine.blend() << '\n';

    auto unblended = AnimationStateMachine::parse(graph);
    unblended.select("extend", .25);
    unblended.advance(.125);
    unblended.select("retract");
    unblended.advance(.1875);
    check(unblended.clip() == 2 && unblended.time() == .0625 &&
          unblended.previousTime() == .3125 && unblended.blend() == 1,
          "An unblended reversal must start at the active fade boundary");
    std::cout << "Unblended reversal: source=" << unblended.previousTime()
              << " target=" << unblended.time() << " blend=" << unblended.blend() << '\n';
}
}
int main(int argc,char** argv){
 try{
  if (argc == 3 && std::string(argv[1]) == "--layered-rig") {
      checkLayeredRig(argv[2]);
      return 0;
  }
  if (argc >= 7 && std::string(argv[1]) == "--linked-scrub") {
      checkLayeredRig(argv[2], std::vector<std::string>(argv+5, argv+argc), argv[3], argv[4]);
      return 0;
  }
  if (argc == 5 && std::string(argv[1]) == "--layered-project") {
      checkLayeredProject(argv[2],argv[3],argv[4]);
      return 0;
  }
  if (argc == 3 && std::string(argv[1]) == "--room-layer") {
      checkRoomLayer(argv[2]);
      return 0;
  }
  if (argc == 3 && std::string(argv[1]) == "--room-events") {
      checkOriginalEventTracks(argv[2]);
      return 0;
  }
  if(argc!=2)return 2;
  checkAnimationEvents();
  checkLayeredGraph();
  checkLayerRestart();
  checkReversibleClock();
  auto machine=AnimationStateMachine::parse(nlohmann::json::parse(R"({"schemaVersion":1,"initial":"idle","states":[{"name":"idle","clip":0},{"name":"run","clip":1}],"transitions":[{"from":"idle","to":"run","parameter":"moving","value":true},{"from":"run","to":"idle","parameter":"moving","value":false}]})"));
  machine.advance(0.25);check(machine.state()=="idle" && machine.time()==0.25,"Idle time must advance");
  machine.set("moving",true);machine.advance(0.125);
  check(machine.state()=="run" && machine.clip()==1 && machine.time()==0.125,"Transition must switch clip and reset time");
  machine.set("moving",false);machine.advance(0.1);check(machine.state()=="idle","Reverse transition must apply");
  auto blended=AnimationStateMachine::parse(nlohmann::json::parse(R"({"schemaVersion":1,"initial":"idle","states":[{"name":"idle","clip":0},{"name":"walk","clip":1}],"transitions":[{"from":"idle","to":"walk","parameter":"moving","value":true,"blendSeconds":0.2}]})"));
  blended.advance(.4);blended.set("moving",true);blended.advance(.05);
  check(blended.previousClip()==0 && std::abs(blended.previousTime()-.45)<1e-9,"Crossfade must advance the outgoing clip");
  check(std::abs(blended.blend()-.25)<1e-6,"Crossfade must retain both poses during transition");
  blended.advance(.15);check(blended.blend()==1,"Crossfade must finish at configured duration");
  blended.select("idle",.2);blended.advance(.05,2);blended.select("walk",.2);
  check(blended.state()=="idle"&&std::abs(blended.blend()-.25)<1e-6,"Interrupted fades must preserve the current mixed pose");
  blended.advance(.15,2);
  check(blended.state()=="walk"&&blended.previousClip()==0&&blended.blend()==0,"Queued transition must begin from the completed outgoing pose");
  const auto oneShotGraph=nlohmann::json::parse(R"({"schemaVersion":3,"initial":"idle",
      "states":[{"name":"idle","clip":0},{"name":"action","clip":1,"loop":false}],
      "transitions":[],"timeline":[{"from":"action","to":"idle","afterSeconds":0.5,"blendSeconds":0.2,
                                   "publishState":true}]})");
  auto oneShot=AnimationStateMachine::parse(oneShotGraph);
  oneShot.select("action");oneShot.advance(.20);oneShot.select("action");oneShot.advance(.10,0);
  check(oneShot.state()=="action" && std::abs(oneShot.time()-.20)<1e-9,"Repeated selection and pause must preserve the active action clock");
  check(!oneShot.advance(.10,2),"A state must publish only when it completes");
  check(oneShot.state()=="action" && std::abs(oneShot.time()-.40)<1e-9,"Playback rate must advance the completion clock");
  check(oneShot.advance(.10,2),"An opted-in completion must publish the resolved state");
  check(oneShot.state()=="idle" && std::abs(oneShot.time()-.10)<1e-9 && oneShot.previousClip()==1
      && std::abs(oneShot.blend()-.25)<1e-6,"Completion must retain the outgoing pose and consume only the remaining frame time in idle");
  oneShot.advance(.2);oneShot.select("action");oneShot.advance(.5);
  check(oneShot.state()=="idle" && std::abs(oneShot.time())<1e-9,"The same one-shot must complete again at its exact boundary");
  auto invalidOneShot=oneShotGraph;
  invalidOneShot["states"][1]["loop"]=true;
  bool loopRejected=false;
  try{(void)AnimationStateMachine::parse(invalidOneShot);}catch(const std::exception&){loopRejected=true;}
  check(loopRejected,"A timed completion must belong to a non-looping state");
  auto privateGraph=oneShotGraph;
  privateGraph["timeline"][0].erase("publishState");
  auto privateOneShot=AnimationStateMachine::parse(privateGraph);
  privateOneShot.select("action");
  check(!privateOneShot.advance(.51) && privateOneShot.state()=="idle",
        "Existing timeline transitions must keep their resolved state private");
  const auto timeline=nlohmann::json::parse(R"({
    "schemaVersion":3,"initial":"enter","states":[{"name":"enter","clip":0},{"name":"turn","clip":1},{"name":"settled","clip":2}],
    "transitions":[],"timeline":[{"from":"enter","to":"turn","afterSeconds":0.8,"blendSeconds":0.25,"startSeconds":0.2},
                                {"from":"turn","to":"settled","afterSeconds":0.5,"blendSeconds":0.1}]})");
  auto authored=AnimationStateMachine::parse(timeline);
  authored.advance(.39,2);
  check(authored.state()=="enter"&&std::abs(authored.time()-.78)<1e-9,"Timed transition started before the source clip boundary");
  authored.advance(.06,2);
  check(authored.state()=="turn"&&std::abs(authored.time()-.3)<1e-9&&std::abs(authored.previousTime()-.9)<1e-9,
        "Crossing the clip boundary must preserve both sample times and the authored target offset");
  check(std::abs(authored.blend()-.2)<1e-6,"Timed fade must use only the frame portion after its source boundary");
  authored.advance(.23,2);
  check(authored.state()=="settled"&&std::abs(authored.time()-.06)<1e-9&&std::abs(authored.blend()-.3)<1e-6,
        "Subsequent exit must wait for the previous non-interruptible transition");
  auto malformed=timeline;
  malformed["timeline"].push_back({{"from","settled"},{"to","enter"},{"afterSeconds",0}});
  bool rejectedCycle=false;
  try{(void)AnimationStateMachine::parse(malformed);}catch(const std::invalid_argument&){rejectedCycle=true;}
  check(rejectedCycle,"Automatic transitions must form finite chains");
  malformed=timeline;
  malformed["timeline"][0]["afterSeconds"]=-.1;
  bool rejectedTime=false;
  try{(void)AnimationStateMachine::parse(malformed);}catch(const std::invalid_argument&){rejectedTime=true;}
  check(rejectedTime,"Negative timed transition boundaries must be rejected");
  const auto routed=nlohmann::json::parse(R"({
    "schemaVersion":4,"initial":"enter",
    "states":[{"name":"enter","clip":0},{"name":"loop","clip":1},{"name":"accent","clip":2},
              {"name":"leave","clip":3},{"name":"idle","clip":4}],
    "signals":["gesture","stop"],
    "transitions":[],
    "timeline":[{"from":"enter","to":"loop","afterSeconds":0.4,"blendSeconds":0.25,"startSeconds":0.1},
                {"from":"accent","to":"loop","afterSeconds":0.15,"blendSeconds":0.1},
                {"from":"leave","to":"idle","afterSeconds":0.3,"blendSeconds":0.05}],
    "branches":[{"from":"loop","to":"accent","signals":["gesture"],"once":true,"blendSeconds":0.1},
                {"from":"loop","to":"leave","signals":["stop"],"blendSeconds":0.2}]})");
  auto signals=AnimationStateMachine::parse(routed);
  signals.advance(.3);
  signals.select("gesture");
  signals.advance(.2);
  check(signals.state()=="loop"&&std::abs(signals.time()-.2)<1e-9&&std::abs(signals.blend()-.4)<1e-6,
        "A signal must wait for the authored entry and retain its destination offset");
  signals.advance(.16);
  check(signals.state()=="accent"&&signals.previousClip()==1&&std::abs(signals.blend()-.1)<1e-6,
        "A queued signal must blend from the completed pose using only remaining frame time");
  signals.advance(.3);
  check(signals.state()=="loop"&&signals.blend()==1,"A consumed signal must not retrigger when the loop resumes");
  signals.select("stop");
  signals.advance(.05);
  check(signals.state()=="leave"&&signals.previousClip()==1&&std::abs(signals.blend()-.25)<1e-6,
        "Changing the signal must run the authored return before choosing the next state");
  signals.advance(.31);
  check(signals.state()=="idle"&&signals.previousClip()==3&&signals.blend()==1,"The return must exit at its authored boundary");
  auto badSignal=routed;
  badSignal["branches"][0]["signals"][0]="unknown";
  bool rejectedSignal=false;
  try{(void)AnimationStateMachine::parse(badSignal);}catch(const std::invalid_argument&){rejectedSignal=true;}
  check(rejectedSignal,"Branch signals must be declared by the animation graph");
  bool invalid=false;try{auto bad=AnimationStateMachine::parse(nlohmann::json::parse(R"({"schemaVersion":1,"initial":"missing","states":[],"transitions":[]})"));(void)bad;}catch(const std::exception&){invalid=true;}check(invalid,"Invalid state graph must be rejected");
  AudioRuntime audio(false);auto sound=audio.load(argv[1],false,0.5F);audio.play(sound);
  auto samples=audio.mix(480);double energy=0;for(float sample:samples)energy+=sample*sample;
  check(energy>0.01,"Real decoder and engine must produce audible samples");
  audio.pauseAll(true);samples=audio.mix(128);for(float sample:samples)check(std::abs(sample)<1e-6F,"Paused engine must produce silence");
  AudioRuntime reference(false);const auto uninterrupted=reference.load(argv[1],false,0.5F);reference.play(uninterrupted);
  const auto opening=reference.mix(480);
  const auto continuation=reference.mix(480);
  check(opening!=continuation,"Audio fixture must distinguish a restart from continuation");
  audio.pauseAll(false);check(audio.playing(sound),"Resume must continue the same source without replaying it");
  const auto resumed=audio.mix(480);
  for(std::size_t i=0;i<resumed.size();++i)check(std::abs(resumed[i]-continuation[i])<1e-6F,
      "Resumed PCM must match the uninterrupted source at the same cursor");
  audio.release(sound);check(!audio.playing(sound),"Released sound must lose its handle");
  invalid=false;try{audio.load("missing.wav",false,1);}catch(const std::exception&){invalid=true;}check(invalid,"Missing audio must be rejected");
  std::cout<<"Animation transitions and real offline miniaudio decoding, playback, pause and release passed\n";
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}

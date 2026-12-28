#include "runtime/AnimationStateMachine.hpp"
#include "runtime/MovementAnimationBinding.hpp"
#include "animation/PresentedPose.hpp"
#include "animation/PoseInertializer.hpp"
#include "animation/QuaternionMath.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

void check(bool passed, const char* reason) {
    if (!passed) throw std::runtime_error(reason);
}
void near(double value, double expected, const char* reason) {
    check(std::abs(value - expected) < 1e-6, reason);
}
template<class F> void rejects(F invoke) {
    try { invoke(); } catch (const std::exception&) { return; }
    throw std::runtime_error("An invalid graph or input was accepted");
}

Json gait() {
    return Json::parse(R"({
        "schemaVersion":6, "initial":"walk",
        "parameters":[{"name":"speed","type":"float","default":1},
                      {"name":"side","type":"float","default":0},
                      {"name":"ready","type":"bool","default":false},
                      {"name":"count","type":"int","default":0},
                      {"name":"request","type":"trigger"}],
        "states":[
            {"name":"walk","clip":0,"syncGroup":"feet","blendSpace":{
                "x":"speed","samples":[{"x":2,"clip":1,"duration":0.5,"phaseOffset":0.25},
                                       {"x":0,"clip":0,"duration":1}]}},
            {"name":"turn","clip":2,"syncGroup":"feet","blendSpace":{
                "x":"speed","y":"side","samples":[{"x":0,"y":0,"clip":2,"duration":2},
                {"x":4,"y":0,"clip":3,"duration":2},{"x":0,"y":4,"clip":4,"duration":1}]}},
            {"name":"wait","clip":5,"loop":false}],
        "transitions":[
            {"from":"walk","to":"turn","blendSeconds":1,"conditions":[
                {"parameter":"request"},{"parameter":"count","op":">=","value":2},
                {"parameter":"ready","value":true},{"parameter":"speed","op":">","value":0}]},
            {"from":"turn","to":"wait","match":"any","blendSeconds":0.5,"conditions":[
                {"parameter":"count","op":"<","value":0},{"parameter":"side","op":"!=","value":1}]}]
    })");
}

AnimationClipSample find(const AnimationStateMachine& machine, unsigned clip) {
    for (const auto& sample : machine.samples()) if (sample.clip == clip) return sample;
    throw std::runtime_error("Missing expected clip");
}

void importedPlans() {
    auto source = Json::parse(R"({
        "schemaVersion":1,"initial":"idle",
        "states":[{"name":"idle","clip":0},{"name":"move","clip":1,"loop":false}],
        "transitions":[{"from":"idle","to":"move","parameter":"run","value":true,"blendSeconds":0.5}]
    })");
    for (int version = 1; version <= 5; ++version) {
        source["schemaVersion"] = version;
        if (version == 2) source["locomotion"] = Json::parse(R"({
            "schemaVersion":1,"smoothingSeconds":0,
            "samples":[{"speed":0,"clip":0,"duration":2},{"speed":2,"clip":2,"duration":0.5}]
        })");
        if (version == 3) source["timeline"] = Json::array();
        if (version == 4) {
            source["signals"] = Json::array({"cancel"});
            source["branches"] = Json::array();
        }
        if (version == 5) source["clipLayers"] = Json::parse(R"([
            {"id":"upper","clip":0,"bones":["root"]}
        ])");
        auto player = AnimationStateMachine::parse(source);
        check(player.parameterMatches("run", "bool") && player.samples().size() == 1,
              "Imported state supplies a compiled rule and initial sample");
        player.advance(.25);
        player.set("run", true);
        check(!player.advance(.125) && player.state() == "move", "Imported edge is private");
        const auto from = find(player, 0), to = find(player, 1);
        near(from.time, .375, "Imported source time");
        near(to.time, .125, "Imported destination time");
        near(from.weight, .75, "Imported source weight");
        near(to.weight, .25, "Imported destination weight");
        check(from.loop && !to.loop && !player.reportsDominantSample(), "Authored transition metadata");
        if (version < 2) continue;
        auto other = AnimationStateMachine::parse(source);
        other.advance(.125, 0, 1.);
        check(other.reportsDominantSample() && other.samples().size() == 2, "Distance-driven graph input");
        near(find(other, 2).time, .125, "Distance phase advances independently of clip playback");
        near(find(other, 2).weight, .5, "Interpolated pace");
        other.advance(.125);
        check(!other.reportsDominantSample() && other.samples().size() == 1, "Release speed input");
        near(find(player, 1).weight, .25, "Plans belong to independent players");
    }
}

void movementBinding() {
    ecs::World world;
    const auto actor = world.createEntity();
    auto data = gait();
    data["parameters"].push_back({{"name","phase"},{"type","int"},{"default",0}});
    data["parameters"].push_back({{"name","grounded"},{"type","bool"},{"default",true}});
    data["parameters"].push_back({{"name","direction"},{"type","trigger"}});
    data["transitions"][0]["conditions"] = Json::array({
        {{"parameter","phase"},{"value",static_cast<int>(game::MovementPhase::Airborne)}},
        {{"parameter","grounded"},{"value",false}}});
    auto machine = AnimationStateMachine::parse(data);
    bindMovementParameters(machine,world,actor);
    machine.advance(0);
    near(find(machine,1).weight,.5,"Absent movement component must preserve the default");
    game::MovementBlackboard movement;
    movement.velocity = {0,4,2};
    movement.grounded = true;
    world.addComponent(actor,movement);
    bindMovementParameters(machine,world,actor);
    machine.advance(.01);
    near(find(machine,1).weight,1,"Vertical velocity must not affect gait");
    auto& tick = *world.tryGet<game::MovementBlackboard>(actor);
    tick.velocity = {0,4,0};
    bindMovementParameters(machine,world,actor);
    machine.advance(0);
    near(find(machine,0).weight,1,"Stopping must replace the previous tick");
    tick.phase = game::MovementPhase::Airborne;
    tick.grounded = false;
    bindMovementParameters(machine,world,actor);
    check(machine.advance(.01),"Typed phase and grounded parameters must drive transitions");
}

void parametersAndSync() {
    auto machine = AnimationStateMachine::parse(Json::parse(gait().dump()));
    auto independent = machine;
    check(machine.usesGraph() && machine.hasParameter("request") && !machine.hasParameter("clip"),
          "Named input declaration");
    check(machine.parameterMatches("request", "trigger") && machine.parameterMatches("ready", "bool") &&
          machine.parameterMatches("count", "int") && machine.parameterMatches("speed", "float") &&
          !machine.parameterMatches("missing", "float") && !machine.parameterMatches("request", "bool") &&
          !machine.parameterMatches("count", "float"), "Exact type identity for native and script inputs");
    machine.trigger("request");
    machine.set("count", 2);
    machine.advance(.2);
    check(machine.state() == "walk", "Failed conjunction retains trigger");
    near(find(machine, 0).time, .3, "Weighted frequency on a shared clock");
    near(find(machine, 1).time, .275, "Phase offset uses cycles");
    rejects([&]{ machine.set("count", 2.); });
    rejects([&]{ machine.set("speed", 2); });
    rejects([&]{ machine.set("ready", 1); });
    rejects([&]{ machine.set("request", true); });
    rejects([&]{ machine.trigger("ready"); });
    rejects([&]{ machine.set("side", std::numeric_limits<float>::infinity()); });
    rejects([&]{ machine.setParameters({{"ready",true},{"side",false}}); });
    machine.advance(0);
    check(machine.state() == "walk", "Invalid parameter patches are atomic");
    machine.setParameters({{"side",1},{"ready",true}});
    check(machine.advance(.2), "Selected condition publishes its state to the animator");
    check(machine.state() == "turn" && machine.samples().size() == 5, "All operands passed");
    near(find(machine, 2).weight, .1, "Triangle origin contribution");
    near(find(machine, 3).weight, .05, "Triangle x contribution");
    near(find(machine, 4).weight, .05, "Triangle y contribution");
    near(find(machine, 2).time, .85, "Target inherited the shared stride");
    near(find(machine, 0).time, .425, "Source clock advanced exactly once");
    near(find(machine, 1).time, .3375, "Source kept the authored phase offset");
    machine.set("side", 2.F);
    machine.advance(.1);
    check(machine.state() == "wait" && machine.samples().size() == 6, "Immediate interruption");
    near(find(machine, 0).weight, .32, "First source preserved");
    near(find(machine, 2).weight, .08, "Second source preserved");
    near(find(machine, 5).weight, .2, "Replacement target entered immediately");
    machine.select("walk");
    machine.advance(0);
    check(machine.state() == "walk", "Winning trigger consumed once");
    machine.set("speed", -2.);
    machine.advance(0);
    check(machine.samples().size() == 1 && machine.samples().front().clip == 0, "Lower clamp");
    machine.set("speed", 4.F);
    machine.advance(0);
    check(machine.samples().size() == 1 && machine.samples().front().clip == 1, "Upper clamp");
    machine.select("turn");
    machine.set("side", 1.F);
    machine.advance(0);
    near(find(machine, 3).weight, .875, "Nearest boundary projection");
    near(find(machine, 4).weight, .125, "Boundary barycentric weight");
    independent.advance(0);
    check(independent.state() == "walk" && independent.samples().size() == 2, "Independent player state");
    near(find(independent, 0).time, 0, "Independent clock");
}

void linkedParameters() {
    auto source = AnimationStateMachine::parse(gait());
    auto other = AnimationStateMachine::parse(gait());
    const auto link = [&](AnimationStateMachine& target, const Json& values) {
        AnimationStateMachine::setLinkedParameters({source, target}, values);
    };
    auto doc = gait();
    doc["parameters"].push_back({{"name", "part"}, {"type", "int"}, {"default", 0}});
    auto extra = AnimationStateMachine::parse(doc);
    doc["parameters"][4]["type"] = "bool";
    doc["parameters"][4]["default"] = false;
    doc["transitions"][0]["conditions"][0]["value"] = true;
    auto mismatched = AnimationStateMachine::parse(doc);
    doc["parameters"][4]["name"] = "another";
    doc["transitions"][0]["conditions"][0]["parameter"] = "another";
    auto missing = AnimationStateMachine::parse(doc);

    rejects([&] { AnimationStateMachine::setLinkedParameters({}, {{"speed", 1}}); });
    rejects([&] { link(mismatched, {{"request", true}, {"speed", 2}}); });
    rejects([&] { link(missing, {{"request", true}, {"speed", 2}}); });
    rejects([&] { link(other, {{"count", 2}, {"speed", false}}); });
    // A bad group cannot arm a trigger, set a count, or move either blend space.
    source.setParameters({{"ready", true}, {"count", 2}});
    other.setParameters({{"ready", true}, {"request", true}});
    for (auto* machine : {&source, &other}) {
        check(!machine->advance(0), "A rejected linked patch leaked an input");
        near(find(*machine, 1).weight, .5, "A rejected group changed the speed");
    }
    // Part-local declarations and pending triggers survive a shared speed change.
    AnimationStateMachine::setLinkedParameters({source, other, extra}, {{"speed", .5}});
    for (auto* machine : {&source, &other, &extra}) {
        machine->advance(0);
        near(find(*machine, 1).weight, .25, "A linked blend space missed the shared input");
    }
    source.trigger("request");
    other.set("count", 2);
    check(source.advance(0) && other.advance(0), "A shared patch overwrote renderer-local inputs");
}

void keyedStateSampling() {
    auto document = Json::parse(R"({
        "schemaVersion":6, "initial":"look",
        "parameters":[{"name":"LookScale","type":"float","default":0}],
        "states":[{"name":"look","clip":7,"loop":false,"duration":2,"timeParameter":"LookScale"}],
        "transitions":[]
    })");
    auto machine = AnimationStateMachine::parse(document);
    near(find(machine, 7).time, 0, "Keyed state starts at the clamped parameter time");
    machine.set("LookScale", -.5F);
    machine.advance(0);
    near(find(machine, 7).time, 0, "Keyed state clamps negative LookScale");
    machine.set("LookScale", .25F);
    machine.advance(0);
    near(find(machine, 7).time, .5, "Keyed state updates at zero delta");
    machine.set("LookScale", 1.5F);
    machine.advance(0);
    near(find(machine, 7).time, 2, "Keyed state clamps high LookScale");

    auto invalid = document;
    invalid["states"][0]["loop"] = true;
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid = document;
    invalid["states"][0].erase("loop");
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid = document;
    invalid["states"][0]["timeParameter"] = "missing";
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid["states"][0]["timeParameter"] = "";
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid = document;
    invalid["parameters"][0]["type"] = "int";
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid = document;
    invalid["states"][0]["duration"] = 0;
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid = document;
    invalid["states"][0]["syncGroup"] = "shared";
    rejects([&] { AnimationStateMachine::parse(invalid); });
    invalid = document;
    invalid["states"][0]["blendSpace"] = Json{{"x", "LookScale"}, {"samples", Json::array({Json{{"x", 0}, {"clip", 7}, {"duration", 2}}})}};
    rejects([&] { AnimationStateMachine::parse(invalid); });
}

void keyedCrossfade() {
    const auto doc = Json::parse(R"({
        "schemaVersion":6, "initial":"look",
        "parameters":[{"name":"focus","type":"float","default":0.25},
                      {"name":"cursor","type":"float","default":0.25}],
        "states":[{"name":"look","clip":7,"loop":false,"duration":2,"timeParameter":"focus"},
                  {"name":"point","clip":7,"loop":false,"duration":2,"timeParameter":"cursor"},
                  {"name":"rest","clip":8}],
        "transitions":[]
    })");
    auto machine = AnimationStateMachine::parse(doc);
    machine.select("point", .4);
    machine.advance(.2);
    machine.set("focus", .75F);
    machine.advance(0);
    const auto pair = machine.samples();
    check(pair.size() == 2, "Independent keyed sources must survive coincident sample times");
    near(pair.front().time, 1.5, "Outgoing keyed source follows the current input at zero delta");
    near(pair.back().time, .5, "Target retains its own input");
    near(pair.front().weight, .5, "Scrubbing does not advance the fade");
    machine.select("rest", .4);
    machine.set("cursor", -1.F);
    machine.advance(.1);
    const auto interrupted = machine.samples();
    check(interrupted.size() == 3, "Interrupting preserves both keyed contributors");
    near(interrupted[0].time, 1.5, "Outgoing keyed time ignores elapsed seconds");
    near(interrupted[1].time, 0, "Interrupted keyed source still clamps input");
    near(interrupted[2].time, .1, "Ordinary target uses the running clock");
    near(interrupted[1].weight, .375, "Interrupted weights are continuous");
    machine.advance(.4);
    check(machine.samples().size() == 1, "Completed transition drops keyed contributors");
}

void geometry() {
    auto data = gait()["states"][1]["blendSpace"];
    for (const auto& point : std::vector<std::pair<int,int>>{{0,2},{1,1},{2,2},{4,4},{2,4}})
        data["samples"].push_back({{"x",point.first},{"y",point.second},{"clip",5},{"duration",1}});
    const BlendSpace space(data);
    for (int x = 0; x <= 16; ++x) for (int y = 0; y <= 16; ++y) {
        double px = 0, py = 0, total = 0;
        for (const auto& item : space.evaluate(x / 4., y / 4.)) {
            const auto& p = space.point(item.index);
            check(item.weight >= 0, "Positive barycentric weights");
            px += p.x * item.weight;
            py += p.y * item.weight;
            total += item.weight;
        }
        near(px, x / 4., "Affine x reproduction");
        near(py, y / 4., "Affine y reproduction");
        near(total, 1, "Unit triangle weights");
    }
}

void transitionsAndSignals() {
    auto doc = gait();
    doc["signals"] = Json::array({"cancel"});
    doc["branches"] = Json::parse(R"([{"from":"turn","to":"wait","signals":["cancel"],
                                      "once":true,"blendSeconds":0.2}])");
    doc["timeline"] = Json::parse(R"([{"from":"wait","to":"walk","afterSeconds":0.1,
                                      "blendSeconds":0.5,"publishState":true}])");
    auto machine = AnimationStateMachine::parse(doc);
    machine.setParameters({{"ready",true},{"side",1},{"count",2},{"request",true}});
    machine.select("cancel");
    check(!machine.advance(.05) && machine.state() == "wait",
          "A private signal can interrupt a parameter transition in the same frame");
    near(find(machine, 5).weight, .25, "Branch blend uses the remaining wall step");
    machine.advance(.025, 0);
    near(find(machine, 5).time, .05, "Paused clip clock");
    near(find(machine, 5).weight, .375, "Wall clock fade");
    check(machine.advance(.1) && machine.state() == "walk", "Timeline interrupts active branch");
    near(find(machine, 5).weight, .5625, "Timeline preserves mixed state at its exact boundary");
    machine.trigger("request");
    check(machine.advance(0) && machine.state() == "turn", "Consumed signal stays inactive");
    check(!machine.advance(0), "Holding the target emits no second publication");
}

void interruptions() {
    auto document = Json::parse(R"({"schemaVersion":6,"parameters":[],"initial":"s0","states":[],"transitions":[]})");
    for (int i = 0; i < 50; ++i)
        document["states"].push_back({{"name","s" + std::to_string(i)},{"clip",i}});
    auto machine = AnimationStateMachine::parse(document);
    for (int i = 1; i < 250; ++i) {
        const auto previous = machine.samples();
        const auto target = "s" + std::to_string(i % 50);
        machine.select(target, .8);
        const auto current = machine.samples();
        check(machine.state() == target && previous.size() == current.size(), "Unqueued interruption");
        for (std::size_t j = 0; j < previous.size(); ++j) {
            near(previous[j].time, current[j].time, "Interrupt retains time");
            near(previous[j].weight, current[j].weight, "Interrupt retains contribution");
            check(previous[j].clip == current[j].clip, "Interrupt retains clip");
        }
        machine.advance(.01);
        double sum = 0;
        for (const auto& sample : machine.samples()) sum += sample.weight;
        near(sum, 1, "Normalized interruption stack");
        check(machine.samples().size() <= 32, "Native blend budget");
    }
    machine.advance(1.);
    check(machine.samples().size() == 1, "Finished fade releases all sources");

    for (auto& state : document["states"]) {
        state["syncGroup"] = "shared";
        state["duration"] = 1;
        state["phaseOffset"] = state.at("clip").get<double>() / 100.;
    }
    machine = AnimationStateMachine::parse(document);
    double phase = 0;
    for (int i = 1; i < 50; ++i) {
        machine.select("s" + std::to_string(i), 1);
        const double step = i == 32 ? .00001 : .035;
        machine.advance(step);
        phase = std::fmod(phase + step, 1.);
        near(find(machine, i).weight, step, "Pruning preserves even tiny incoming samples");
        for (const auto& sample : machine.samples())
            near(sample.time, std::fmod(phase + sample.clip / 100., 1.), "Pruned sources share one stride phase");
    }
}

void maskAndTimeline() {
    // Independent articulated tool. The mount sub-tree must not match "mount2".
    LoadedAsset asset;
    asset.nodes = {{"rig"}, {"mount",0}, {"hook",1}, {"mount2",0}};
    asset.defaultMorphWeights.resize(asset.nodes.size());
    for (const float step : {2.F, 4.F, 8.F}) {
        AssetAnimation clip;
        clip.endTime = 1;
        AssetAnimationSampler sampler;
        sampler.inputTimes = {0,1};
        sampler.outputValues = {{0,0,0,0},{step,0,0,0}};
        clip.samplers.push_back(std::move(sampler));
        for (unsigned node = 0; node < 4; ++node)
            clip.channels.push_back({0,node,AssetAnimationPath::Translation});
        asset.animations.push_back(std::move(clip));
    }
    auto doc = Json::parse(R"({
        "schemaVersion":6, "initial":"lift", "parameters":[], "transitions":[],
        "states":[{"name":"lift","clip":0,"loop":false},{"name":"hold","clip":1}],
        "timeline":[{"from":"lift","afterSeconds":0.75,"to":"hold","publishState":true}],
        "clipLayers":[
            {"id":"swing","clip":1,"bones":["rig/mount","rig/mount/hook"],"includeDescendants":true,
             "rate":2,"weight":0.5,"blendMode":"override","loop":false},
            {"id":"hook","clip":2,"bones":["rig/mount/hook"],"blendMode":"additive",
             "referenceSeconds":0.125,"weight":0.25,"loop":false,"restartOn":["hold"]}]
    })");
    auto machine = AnimationStateMachine::parse(doc);
    const auto paths = animationSkeletonPaths(asset);
    machine.bindSkeleton(paths);
    machine.bindSkeleton(paths);
    check(machine.clipLayers()[0].layer->bones.size() == 2, "Overlapping roots deduplicated");
    rejects([&]{ machine.bindSkeleton({"rig","rig/mount"}); });
    validateMaskedAnimationLayers(asset, machine.clipLayers());
    machine.advance(.5);
    NodeAnimationFrame frame;
    frame.samples = machine.samples();
    frame.clipLayers = machine.clipLayers();
    const auto pose = samplePresentedAnimationPose(asset, frame);
    near(pose.local[0].translation[0], 1, "Base motion outside mask");
    near(pose.local[1].translation[0], 2.5, "Weighted override");
    near(pose.local[2].translation[0], 3.25, "Additive delta relative to reference");
    near(pose.local[3].translation[0], 1, "Sibling prefix isolation");
    check(machine.advance(.4), "Timeline publishes resolved state");
    near(machine.clipLayers()[0].time, 1.8, "Independent continuous layer");
    near(machine.clipLayers()[1].time, .15, "Layer restart consumes remaining wall time");
    near(machine.samples().front().time, .15, "Timeline updates graph clock");
    doc["clipLayers"][0]["bones"] = Json::array({"rig/mount"});
    auto expanded = AnimationStateMachine::parse(doc);
    expanded.bindSkeleton(paths);
    check(expanded.clipLayers()[0].layer->bones.size() == 2, "Descendant auto-expansion");

    doc["clipLayers"] = Json::array();
    Json times = Json::object();
    for (int i = 0; i < 8; ++i) {
        const auto key = "channel" + std::to_string(i);
        doc["clipLayers"].push_back({{"id",key}, {"clip",1}, {"bones",{"rig/mount"}},
                                     {"loop",false}, {"timeParameter",key}});
        times[key] = (i + 1) * .125;
    }
    auto full = AnimationStateMachine::parse(doc);
    full.bindSkeleton(paths);
    validateMaskedAnimationLayers(asset, full.clipLayers());
    const auto sampled = full.presentationClipLayers(&times);
    check(sampled.size() == 8, "All eight keyed layers reach presentation");
    for (std::size_t i = 0; i < sampled.size(); ++i) {
        near(sampled[i].time, (i + 1) * .125, "Each layer samples its own parameter");
        near(full.clipLayers()[i].time, 0, "Sampling preserves graph time");
    }
    times["extra"] = 0;
    rejects([&]{ full.presentationClipLayers(&times); });
    doc["clipLayers"].push_back({{"id","extra"}, {"clip",1}, {"bones",{"rig/mount"}}});
    rejects([&]{ AnimationStateMachine::parse(doc); });
}

void inertialInterruptions() {
    auto document = Json::parse(R"({
        "schemaVersion":6, "inertialization":{"schemaVersion":1}, "initial":"a",
        "parameters":[{"name":"switch","type":"trigger"}],
        "states":[{"name":"a","clip":0},{"name":"b","clip":1}],
        "transitions":[
            {"from":"a","to":"b","blendSeconds":0.5,"conditions":[{"parameter":"switch"}]},
            {"from":"b","to":"a","blendSeconds":0.5,"conditions":[{"parameter":"switch"}]}]
    })");
    LoadedAsset asset;
    asset.nodes = {{"pivot"}, {"arm",0}};
    asset.defaultMorphWeights.resize(2);
    const auto measure = [&](int fps) {
        auto machine = AnimationStateMachine::parse(document);
        PoseInertializer history;
        const double dt = 1. / fps;
        double last = 0, speed = 0, peak = 0;
        for (int i = 0; i <= 4 * fps; ++i) {
            const bool change = i > 0 && i <= 3 * fps && i % (fps/10) == 0;
            if (change) machine.trigger("switch");
            check(machine.advance(i ? dt : 0) == change, "Trigger delivery under interruption");
            auto pose = bindAnimationPose(asset);
            const auto samples = machine.samples();
            check(samples.size() == 1 && samples.front().clip == machine.clip(),
                  "Inertialization must not sample interrupted clips");
            const float x = machine.clip() ? .8F : 0.F;
            const float sign = i % 2 ? -1.F : 1.F;
            pose.local[0].translation[0] = x;
            pose.local[1].rotation = {0, sign*std::sin(x*.5F), 0, sign*std::cos(x*.5F)};
            history.apply(asset, pose, machine.inertialization(), i ? dt : 0);
            const auto& q = pose.local[1].rotation;
            const double angle = 2*std::atan(q[1]/q[3]);
            check(std::abs(angle - pose.local[0].translation[0]) < .0001,
                  "Translation and quaternion tangent must agree");
            const double next = (angle-last) / dt;
            if (change) peak = std::max(peak, std::abs(next-speed));
            last = angle;
            speed = next;
        }
        check(!history.active() && last == 0, "Finite transition must reach the exact target");
        std::cout << "Interruptions at " << fps << " Hz, maximum velocity change " << peak << " rad/s\n";
        return peak;
    };
    const double a = measure(30), b = measure(60), c = measure(120);
    check(a < .16 && b < a*.5 && c < b*.5, "Angular velocity continuity must converge");
    auto machine = AnimationStateMachine::parse(document);
    PoseInertializer history;
    auto pose = bindAnimationPose(asset);
    history.apply(asset,pose,machine.inertialization(),0);
    machine.select("b",.5);
    pose.local[0].translation[0] = 1;
    history.apply(asset,pose,machine.inertialization(),0);
    check(history.active() && pose.local[0].translation[0] == 0, "No pose step on a zero-delta trigger");
    machine.select("a",0);
    pose.local[0].translation[0] = 2;
    history.apply(asset,pose,machine.inertialization(),0);
    check(!history.active() && pose.local[0].translation[0] == 2, "Immediate cut");
    rejects([&]{ history.apply(asset,pose,machine.inertialization(),-1); });
    history.reset();
    machine.select("b",1);
    history.apply(asset,pose,machine.inertialization(),0);
    check(!history.active(), "Reset drops earlier skeleton history");
}

// Angular velocity in the parent frame, using the shortest relative rotation.
std::array<double, 3> angularVelocity(const std::array<float, 4>& next,
                                     const std::array<float, 4>& previous, double dt) {
    const auto axis = quaternionProduct(next, quaternionConjugate(previous));
    const double length = std::hypot(axis[0], axis[1], axis[2]);
    if (length == 0) return {};
    const double rate = 2 * std::atan2(length, std::abs(axis[3])) / (length * dt);
    const double signedRate = axis[3] < 0 ? -rate : rate;
    return {axis[0]*signedRate, axis[1]*signedRate, axis[2]*signedRate};
}

struct InterruptionMetrics {
    std::array<unsigned, 33> samplingHistogram{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    std::array<double, 3> velocity{};
    double peakSpeed = 0;
    double peakChange = 0;
    unsigned clipCalls = 0;

    void record(const AssetPose& pose, std::size_t samples, double dt, bool interrupted) {
        ++samplingHistogram.at(samples);
        clipCalls += static_cast<unsigned>(samples);
        const auto next = pose.local[1].rotation;
        if (dt > 0) {
            const auto speed = angularVelocity(next, rotation, dt);
            peakSpeed = std::max(peakSpeed, std::hypot(speed[0], speed[1], speed[2]));
            if (interrupted)
                peakChange = std::max(peakChange, std::hypot(speed[0]-velocity[0],
                    speed[1]-velocity[1], speed[2]-velocity[2]));
            velocity = speed;
        }
        rotation = next;
    }

    void report(const char* mode, int fps) const {
        std::cout << mode << " at " << fps << " Hz, frames by clip count";
        for (unsigned n = 1; n < samplingHistogram.size(); ++n) {
            if (!samplingHistogram[n]) continue;
            std::cout << ' ' << n << '=' << samplingHistogram[n];
        }
        std::cout << ", clip calls " << clipCalls << ", peak speed " << peakSpeed
                  << " rad/s, peak interruption change " << peakChange << " rad/s\n";
    }
};

void randomInertialInterruptions() {
    auto graph = gait();
    auto& states = graph["states"];
    states[2] = states[1];
    states[2]["name"] = "side-step";
    states[2]["clip"] = 5;
    for (unsigned i = 0; i < 3; ++i) states[2]["blendSpace"]["samples"][i]["clip"] = 5+i;
    for (auto& state : states) {
        for (auto& sample : state["blendSpace"]["samples"]) sample["duration"] = 1;
    }
    graph["parameters"].push_back({{"name","destination"},{"type","int"},{"default",0}});
    graph["transitions"] = Json::array();
    const auto duration = [](unsigned from, unsigned to) { return .25+.05*(from*2+to); };
    for (unsigned from = 0; from < states.size(); ++from) {
        for (unsigned to = 0; to < states.size(); ++to) {
            if (from == to) continue;
            graph["transitions"].push_back({
                {"from", states[from]["name"]}, {"to", states[to]["name"]},
                {"blendSeconds", duration(from,to)},
                {"conditions", Json::array({{{"parameter","request"}},
                    {{"parameter","destination"},{"value",to}}})}});
        }
    }
    auto inertialGraph = graph;
    inertialGraph["inertialization"] = {{"schemaVersion",1}};
    const std::array<BlendSpace, 3> spaces{BlendSpace(states[0]["blendSpace"]),
        BlendSpace(states[1]["blendSpace"]), BlendSpace(states[2]["blendSpace"])};

    LoadedAsset asset;
    asset.nodes = {{"pivot"}, {"arm",0}};
    asset.defaultMorphWeights.resize(asset.nodes.size());
    for (unsigned i = 0; i < 8; ++i) {
        AssetAnimation clip;
        clip.endTime = 1;
        AssetAnimationSampler sampler;
        sampler.inputTimes = {0, .25F, .5F, .75F, 1.F};
        for (const float swing : {0.F, .18F, 0.F, -.18F, 0.F}) {
            const float yaw = (.10F*i-.30F)*.5F;
            sampler.outputValues.push_back({std::sin(swing)*std::cos(yaw),
                std::cos(swing)*std::sin(yaw), std::sin(swing)*std::sin(yaw),
                std::cos(swing)*std::cos(yaw)});
        }
        clip.samplers.push_back(std::move(sampler));
        clip.channels.push_back({0,1,AssetAnimationPath::Rotation});
        asset.animations.push_back(std::move(clip));
    }

    // Generate once on a common 30 Hz grid with the standardized MT19937 engine.
    // Each step begins at the same wall time in all three replays.
    constexpr unsigned seed = 0x3C2026;
    std::mt19937 random(seed);
    struct Interruption { int tick; unsigned target; };
    std::vector<Interruption> route;
    int tick = 0;
    unsigned target = 0;
    for (unsigned i = 0; i < 120; ++i) {
        tick += 2 + static_cast<int>(random()%6);
        target = (target+1+random()%2)%3;
        route.push_back({tick, target});
    }
    std::cout << "Random interruption seed " << seed << ", transitions " << route.size()
              << ", final trigger tick " << tick << '\n';

    const auto measure = [&](int fps) {
        auto mixed = AnimationStateMachine::parse(graph);
        auto inertial = AnimationStateMachine::parse(inertialGraph);
        const auto initialGeneration = inertial.inertialization().generation;
        PoseInertializer history;
        InterruptionMetrics baseline, result;
        std::size_t next = 0;
        unsigned state = 0, mixedFrames = 0;
        for (int i = 0; i <= (tick+30)*fps/30; ++i) {
            const unsigned previous = state;
            const bool trigger = next < route.size() && i == route[next].tick*fps/30+1;
            if (trigger) state = route[next++].target;
            const bool interrupted = trigger && next > 1;
            if (interrupted) check(history.active() && mixed.blend() < 1,
                                   "A random request must interrupt both active transitions");
            const double time = static_cast<double>(i)/fps;
            const double x = 1.1+1.1*std::sin(2.4*time);
            const double y = 1.4+.95*std::sin(3.1*time+.5);
            const double dt = i ? 1./fps : 0;
            for (auto* machine : {&mixed, &inertial}) {
                machine->set("speed", x);
                machine->set("side", y);
                if (trigger) {
                    machine->set("destination", static_cast<int>(state));
                    machine->trigger("request");
                }
                check(machine->advance(dt) == trigger && machine->state() == states[state]["name"],
                      "Random trigger must take effect on its scheduled tick");
            }
            const auto request = inertial.inertialization();
            check(request.generation == initialGeneration+next,
                  "One inertialization request per delivered trigger");
            if (trigger) near(request.duration,duration(previous,state), "Authored duration per random transition");
            const auto raw = mixed.samples();
            const auto active = inertial.samples();
            const auto targetWeights = spaces[state].evaluate(x,y);
            check(active.size() == targetWeights.size(), "Inertial sample count must equal the current blend-space target");
            for (const auto& weight : targetWeights) {
                const auto& point = spaces[state].point(weight.index);
                const auto sample = std::find_if(active.begin(),active.end(),
                    [&](const auto& item) { return item.clip == point.clip; });
                check(sample != active.end(), "Every expected target clip is evaluated");
                near(sample->weight, weight.weight, "Target blend-space weight");
            }
            const auto positive = [](const auto& samples) {
                return static_cast<std::size_t>(std::count_if(samples.begin(),samples.end(),
                    [](const auto& sample) { return sample.weight > 0; }));
            };
            const auto rawCalls = positive(raw), targetCalls = positive(active);
            check(rawCalls >= targetCalls, "The same live target participates in both modes");
            if (rawCalls > targetCalls) ++mixedFrames;

            auto pose = sampleAnimationBlend(asset, active);
            const auto targetRotation = pose.local[1].rotation;
            history.apply(asset, pose, request, dt);
            if (!history.active()) check(pose.local[1].rotation == targetRotation, "Settled rotation must match target");
            baseline.record(sampleAnimationBlend(asset,raw), rawCalls, dt, interrupted);
            result.record(pose, targetCalls, dt, interrupted);
        }
        check(next == route.size() && !history.active(), "Every random trigger delivered and final pose settled");
        check(result.samplingHistogram[1] && result.samplingHistogram[2] && result.samplingHistogram[3],
              "Route exercises one, two and three target samples");
        check(mixedFrames > static_cast<unsigned>(tick*fps/60), "Source sampling is exercised throughout the run");
        check(result.clipCalls*2 < baseline.clipCalls, "Inertialization removes more than half the clip calls on this route");
        check(result.peakChange < baseline.peakChange, "Inertialization reduces the interruption speed change");
        baseline.report("Crossfade",fps);
        result.report("Inertialization",fps);
        return result;
    };
    const auto a = measure(30), b = measure(60), c = measure(120);
    check(a.peakChange < .6 && c.peakChange < .05 &&
          b.peakChange < a.peakChange*.65 && c.peakChange < b.peakChange*.65,
          "Peak angular velocity change at random interruptions must converge");
    check(c.peakSpeed < 6 && std::abs(c.peakSpeed-b.peakSpeed) < .65*std::abs(b.peakSpeed-a.peakSpeed),
          "Full-curve angular speed peak must stay bounded and converge");
}

void conditionalExitTimes() {
    const auto graph = Json::parse(R"({
      "schemaVersion":6,"initial":"rest","parameters":[{"name":"go","type":"trigger"}],
      "states":[{"name":"rest","clip":0},{"name":"push","clip":1},{"name":"late","clip":2}],
      "transitions":[
        {"from":"rest","to":"late","afterSeconds":0.5,"conditions":[{"parameter":"go"}]},
        {"from":"rest","to":"push","afterSeconds":0.25,"startSeconds":0.125,"blendSeconds":0.5,
         "conditions":[{"parameter":"go"}]},
        {"from":"push","to":"rest","conditions":[{"parameter":"go"}]}
      ]})");
    auto single = AnimationStateMachine::parse(graph);
    single.trigger("go");
    check(!single.advance(.5,0), "A paused clock cannot cross a gate");
    auto split = single;
    check(single.advance(.375,2) && single.state()=="push","Earliest simultaneous conditional exit");
    near(single.time(),.625,"Target offset and residual clip time");
    near(single.previousTime(),.75,"Source keeps advancing during a delayed fade");
    near(single.blend(),.5,"Delayed fade uses remaining wall time");
    check(!split.advance(.0625,2) && split.advance(.0625,2),"Latched trigger fires at exact exit time");
    near(split.time(),.125,"Target starts at authored offset");
    check(!split.advance(.25,2),"Consumed trigger does not fire again");
    near(find(split,1).weight,find(single,1).weight,"Frame partition invariant");
    near(find(split,1).time,find(single,1).time,"Target sample clock is partition invariant");
    split.trigger("go");
    check(split.advance(0) && split.time()==0 && split.state()=="rest","Return edge resets offset");
    auto timed = graph;
    timed["timeline"] = Json::parse(R"([{"from":"rest","to":"late","afterSeconds":0.125}])");
    timed["transitions"].push_back(Json::parse(R"({"from":"late","to":"push","conditions":[{"parameter":"go"}]})"));
    auto preempted = AnimationStateMachine::parse(timed);
    preempted.trigger("go");
    preempted.advance(.5);
    check(preempted.state()=="late","Earlier timeline preempts delayed rule");
    check(preempted.advance(0) && preempted.state()=="push","Preempted rule leaves the trigger latched");
    auto looping = graph;
    looping["states"][0]["duration"] = 1.;
    looping["transitions"].erase(0);
    looping["transitions"][0]["repeatExit"] = true;
    auto repeat = AnimationStateMachine::parse(looping);
    check(!repeat.advance(.25), "The first exit passes before a trigger arrives");
    repeat.trigger("go");
    check(!repeat.advance(0) && !repeat.advance(.5), "A missed exit stays closed until the next loop");
    auto partition = repeat;
    check(repeat.advance(.375,2) && repeat.state()=="push", "Recurring exit did not consume a latched trigger");
    near(repeat.time(), .375, "Next loop preserves target offset and residual time");
    check(partition.advance(.25,2) && !partition.advance(.125,2), "Split exit repeats a consumed trigger");
    near(partition.time(), repeat.time(), "Loop timing depends on frame partition");
    near(partition.blend(), repeat.blend(), "Loop transition blend depends on frame partition");
    looping["states"][0]["loop"] = false;
    rejects([&]{ AnimationStateMachine::parse(looping); });
    looping["states"][0]["loop"] = true;
    looping["transitions"][0]["afterSeconds"] = 1.;
    rejects([&]{ AnimationStateMachine::parse(looping); });
    for (auto field : {"afterSeconds","startSeconds"}) {
        auto invalid = graph;
        invalid["transitions"][1][field] = -1;
        rejects([&]{ AnimationStateMachine::parse(invalid); });
    }
}

void parallelGraphs() {
    using Path = AssetAnimationPath;
    LoadedAsset asset;
    asset.nodes = {{"rig"}, {"head",0}, {"hand",0}};
    asset.defaultMorphWeights.resize(3);
    asset.defaultMorphWeights[1] = {.1F,.3F};
    const auto clip = [&](unsigned node, Path path, AnimationCurve curve) {
        auto& result = asset.animations.emplace_back();
        result.endTime = 1;
        result.samplers.emplace_back().curve = std::move(curve);
        result.channels.push_back({0,node,path});
    };
    clip(0, Path::Translation, {{0,1},{0,0,0, 2,0,0},3});
    clip(1, Path::Translation, {{0,1},{1,0,0, 1,0,0},3});
    asset.animations.back().channels.push_back({0,2,Path::Translation});
    clip(1, Path::Translation, {{0,1},{5,0,0, 5,0,0},3});
    clip(1, Path::Weights, {{0,1},{.2F,.6F,.2F,.6F},2});
    clip(1, Path::Weights, {{0,1},{1,.8F,1,.8F},2});
    clip(2, Path::Translation, {{0,1},{0,0,0, 8,0,0},3});
    clip(1, Path::Translation, {{0,1},{0,0,0, 4,0,0},3});
    clip(1, Path::Weights, {{0,1},{.1F,.25F,.1F,.75F},2});
    const auto prepared = PreparedAssetAnimations(asset);
    auto graph = Json::parse(R"({
        "schemaVersion":7,"initial":"move","states":[{"name":"move","clip":0}],"transitions":[],
        "parameters":[{"name":"pulse","type":"trigger"},{"name":"allow","type":"bool","default":true}],
        "inertialization":{"schemaVersion":1},
        "graphLayers":[
            {"id":"look","mask":[{"path":"rig/head","weight":0.5}],"graph":{
                "schemaVersion":6,"initial":"a","states":[{"name":"a","clip":1},{"name":"b","clip":2}],
                "transitions":[{"from":"a","to":"b","blendSeconds":0.5,
                    "conditions":[{"parameter":"pulse"},{"parameter":"allow","value":true}]},
                    {"from":"b","to":"a","blendSeconds":0.25,"conditions":[{"parameter":"pulse"}]}]}},
            {"id":"mouth","mask":[{"path":"rig/head"}],"graph":{
                "schemaVersion":6,"initial":"a","states":[{"name":"a","clip":3},{"name":"b","clip":4}],
                "transitions":[{"from":"a","to":"b","blendSeconds":0.25,"conditions":[{"parameter":"pulse"}]}]}},
            {"id":"hold","weight":0.75,"mask":[{"path":"rig/hand"}],"graph":{
                "schemaVersion":6,"initial":"a","states":[{"name":"a","clip":5}],"transitions":[]}},
            {"id":"breath","blendMode":"additive","weight":0.5,"referenceSeconds":0.125,
             "mask":[{"path":"rig/head","weight":0.25}],"graph":{
                "schemaVersion":6,"initial":"a","states":[{"name":"a","clip":6}],"transitions":[]}}
        ]})");
    const auto bind = [&](const Json& doc) {
        auto machine = AnimationStateMachine::parse(Json::parse(doc.dump()));
        machine.bindLayerModel(asset);
        return machine;
    };
    auto machine = bind(graph);
    // Duplicate helper nodes are legal when motion channels use indices.
    auto helpers = asset;
    helpers.nodes.push_back({"marker", 0});
    helpers.nodes.push_back({"marker", 0});
    helpers.defaultMorphWeights.resize(helpers.nodes.size());
    auto attached = machine;
    attached.bindLayerModel(helpers);
    const auto bound = attached.clipLayers().front().layer;
    check(bound->nodeWeights == std::vector<float>({0, .5F, 0, 0, 0}), "An unrelated helper changed the mask");
    rejects([&] { static_cast<void>(animationSkeletonPaths(helpers)); }); // Expression names must still be unique.
    helpers.nodes.back().name = "head";
    rejects([&] { attached.bindLayerModel(helpers); });
    check(attached.clipLayers().front().layer == bound, "Ambiguous rebind replaced the valid mask");
    helpers.nodes.back().parent = 4;
    rejects([&] { attached.bindLayerModel(helpers); });
    const auto independent = machine;
    GraphLayerHistory history;
    const auto tick = [&](double delta) {
        check(!machine.advance(delta), "Overlay transitions stay private");
        NodeAnimationFrame frame;
        frame.samples = machine.samples();
        frame.clipLayers = machine.presentationClipLayers(nullptr);
        return history.sample(asset, frame, &prepared, machine.inertialization(), delta);
    };
    const auto first = tick(.125);
    near(first.local[1].translation[0], .5, "Morph-only track leaves the head translation intact");
    near(first.local[2].translation[0], .75, "Head mask excludes the authored hand track");
    machine.trigger("pulse");
    const auto mid = tick(.125);
    near(mid.local[0].translation[0], .5, "Base clock keeps running");
    near(mid.local[1].translation[0], 1.0625, "Distinct weights on overlapping override and additive masks");
    near(mid.morphWeights.at(1).at(0), .6, "Same trigger reaches two independent crossfades");
    near(mid.morphWeights.at(1).at(1), .7, "An undeclared mask keeps the whole weight track");
    near(mid.local[2].translation[0], 1.5, "Unrelated layer keeps playing");
    check(independent.clipLayers()[0].state == "a" && machine.clipLayers()[0].state == "b",
          "Copied players own independent state");
    const auto before = tick(.03125);
    check(machine.clipLayers()[0].state == "b", "Trigger consumed across all layers");
    machine.trigger("pulse");
    const auto interrupted = tick(0);
    near(interrupted.local[1].translation[0], before.local[1].translation[0], "Interrupt starts at displayed pose");
    near(machine.clipLayers()[0].interruptionSeconds, .25, "Interrupt requests per-layer history");
    const auto after = tick(.03125);
    near(after.local[2].translation[0], 1.875, "Interrupted mask does not inertialize other layers");
    near(after.morphWeights.at(1).at(0), .8, "Mouth clock independent of head interruption");
    near(tick(.25).local[1].translation[0], .71875, "Interrupted layer converges to live target");

    auto gated = graph;
    for (int i : {0,1}) {
        auto& rule = gated["graphLayers"][i]["graph"]["transitions"][0];
        rule["afterSeconds"] = i == 0 ? .25 : .375;
        rule["startSeconds"] = i == 0 ? .125 : .5;
        rule["conditions"] = Json::parse(R"([{"parameter":"allow","value":true}])");
    }
    auto staggered = bind(gated);
    staggered.advance(.3125);
    check(staggered.clipLayers()[0].state=="b" && staggered.clipLayers()[1].state=="a","Per-layer exit gates");
    near(staggered.clipLayers()[0].time,.1875,"Early layer offset");
    staggered.advance(.125);
    near(staggered.clipLayers()[1].time,.5625,"Independent later offset");
    near(staggered.clipLayers()[2].time,.4375,"Continuous hand layer ignores sibling exits");

    auto timed = graph;
    timed["graphLayers"][0]["graph"]["timeline"] = Json::parse(R"([
        {"from":"b","to":"a","afterSeconds":0.125,"blendSeconds":0.25}])");
    auto returning = bind(timed);
    returning.trigger("pulse");
    returning.advance(.125);
    check(returning.clipLayers()[0].state == "a", "Layer timeline preempts a fade");
    near(returning.clipLayers()[0].interruptionSeconds,.25,"Timed exit preserves interruption history");

    auto events = graph;
    events["graphLayers"][2]["graph"]["states"][0]["clip"] = 0;
    events["eventTracks"] = Json::parse(R"([{"clip":0,"duration":1,"events":[{
        "name":"beat","seconds":0.25,"ordinal":0,"sourceSeconds":0.25,"source":"Move.anim",
        "intParameter":2,"floatParameter":0.75,"data":"pulse","objectReferenceParameter":{},"messageOptions":0
    }]}])");
    auto reporter = bind(events);
    reporter.advance(.25);
    const auto dispatched = reporter.takeEvents();
    check(dispatched.size()==1 && dispatched[0][0]=="beat" && dispatched[0][6]=="pulse" &&
          dispatched[0][10]=="move", "Shared clips publish a single root event with payload");
    reporter.advance(0);
    check(reporter.takeEvents().empty(), "A stationary boundary never duplicates an event");
    reporter.advance(1);
    check(reporter.takeEvents().size()==1, "One root event per subsequent loop");
    events["graphLayers"][2]["graph"]["eventTracks"] = events["eventTracks"];
    rejects([&]{ bind(events); });

    auto sparse = graph;
    sparse["graphLayers"][1]["morphChannels"] = Json::parse(R"([
        {"clip":3,"node":1,"targets":[0]}, {"clip":4,"node":1,"targets":[0]}])");
    sparse["graphLayers"].push_back(Json::parse(R"({"id":"blink",
        "morphChannels":[{"clip":7,"node":1,"targets":[1]}],
        "graph":{"schemaVersion":6,"initial":"eye","states":[{"name":"eye","clip":7}],"transitions":[]}})"));
    for (const bool additive : {false,true}) {
        sparse["graphLayers"].back()["blendMode"] = additive ? "additive" : "override";
        auto face = bind(sparse);
        face.trigger("pulse");
        face.advance(.125);
        NodeAnimationFrame sample;
        sample.samples = face.samples();
        sample.clipLayers = face.presentationClipLayers(nullptr);
        const auto output = samplePresentedAnimationPose(asset,sample,&prepared);
        near(output.morphWeights[1][0],.6,"Blink must not reset the mouth");
        near(output.morphWeights[1][1],additive ? .3625 : .3125,"Distinct shape channel on a shared mesh");
    }
    // Keep the face, gaze and mouth live on the same mesh. The mixer scales
    // the output of the entire crossfade, never the normalized clip samples.
    auto driven = sparse;
    driven["parameters"].push_back({{"name","MouthWeight"},{"type","float"},{"default",.5}});
    driven["graphLayers"][1]["weightParameter"] = "MouthWeight";
    driven["graphLayers"][1]["weight"] = .8;
    driven["graphLayers"].back()["weightParameter"] = "MouthWeight";
    auto lips = bind(driven);
    const auto record = [&](double delta) {
        lips.advance(delta);
        NodeAnimationFrame frame;
        frame.samples = lips.samples();
        frame.clipLayers = lips.presentationClipLayers(nullptr);
        return frame;
    };
    lips.trigger("pulse");
    const auto held = record(.125);
    const auto shapes = [&](const auto& frame) {
        return samplePresentedAnimationPose(asset,frame,&prepared).morphWeights.at(1);
    };
    near(held.clipLayers[1].effectiveWeight(),.4,"Authored gain times graph default");
    near(shapes(held)[0],.3,"Partial override over the incoming expression");
    near(shapes(held)[1],.33125,"Partial additive blink relative to reference");
    lips.set("MouthWeight",-1.F);
    const auto quiet = record(.125);
    near(shapes(quiet)[0],.1,"Zero gain releases the mouth");
    near(shapes(quiet)[1],.3,"Zero gain releases the eye");
    lips.set("MouthWeight",2.F);
    const auto voiced = record(0);
    near(shapes(voiced)[0],.82,"Silent layers still finish their transitions");
    near(shapes(voiced)[1],.425,"Layer gain saturates at unity");
    check(voiced.clipLayers[1].layer == held.clipLayers[1].layer, "Gain changes must reuse the mask");
    near(shapes(held)[0],.3,"Changing live inputs mutated a retained frame");
    auto slots = sparse;
    slots["parameters"].push_back({{"name","Frames"},{"type","int"},{"default",0}});
    slots["parameters"].push_back({{"name","Hat"},{"type","int"},{"default",0}});
    auto& slotLayer = slots["graphLayers"].back();
    slotLayer["blendMode"] = "override";
    slotLayer["visibilitySets"] = Json::parse(R"([
        {"parameter":"Frames","choices":[[0,1],[0],[]]},
        {"parameter":"Hat","choices":[[],[2]]}])");
    auto costume = bind(slots);
    const auto snapshot = [&](auto& animator) {
        animator.advance(0.);
        NodeAnimationFrame frame;
        frame.samples = animator.samples();
        frame.clipLayers = animator.presentationClipLayers(nullptr);
        return frame;
    };
    const auto opacities = [&](const NodeAnimationFrame& frame, float a, float b, float c) {
        const auto out = samplePresentedAnimationPose(asset,frame,&prepared);
        near(out.local[0].opacity,a,"Shared visibility member");
        near(out.local[1].opacity,b,"Exclusive visibility member");
        near(out.local[2].opacity,c,"Independent visibility set");
    };
    costume.trigger("pulse");
    costume.advance(.125);
    const auto original = snapshot(costume);
    costume.setParameters({{"Frames",1},{"Hat",1}});
    auto switched = snapshot(costume);
    opacities(switched,1,0,1);
    near(shapes(switched)[0],.6,"A costume change must preserve expression crossfades");
    near(shapes(switched)[1],.3125,"A costume change must preserve independent blink weights");
    opacities(original,1,1,0);
    check(switched.clipLayers.size()==5 && switched.clipLayers.back().layer == original.clipLayers.back().layer,
          "Selections must share their bound tables without allocating new layers");
    rejects([&]{ costume.set("Frames",-1); });
    rejects([&]{ costume.setParameters({{"Frames",2},{"Hat",2}}); });
    auto limited = slots;
    limited["graphLayers"].back()["visibilitySets"][0]["choices"].erase(2);
    auto other = bind(limited);
    rejects([&]{ AnimationStateMachine::setLinkedParameters({costume,other},{{"Frames",2},{"Hat",1}}); });
    opacities(snapshot(costume),1,0,1);
    opacities(snapshot(other),1,1,0);
    AnimationStateMachine::setLinkedParameters({costume,other},{{"Frames",1},{"Hat",0}});
    opacities(snapshot(other),1,0,0);
    costume.set("Frames",2);
    opacities(snapshot(costume),0,0,0);
    auto normalized = slots;
    normalized["parameters"][2] = {{"name","Frames"},{"type","float"},{"default",1./6.}};
    auto& control = normalized["graphLayers"].back()["visibilitySets"][0];
    rejects([&]{ bind(normalized); });
    control["encoding"] = "normalized";
    auto slider = bind(normalized);
    opacities(snapshot(slider),1,1,0);
    slider.set("Frames",.5F);
    opacities(snapshot(slider),1,0,0);
    slider.set("Frames",1.F);
    opacities(snapshot(slider),0,0,0);
    rejects([&]{ slider.setParameters({{"Frames",1.01},{"Hat",1}}); });
    rejects([&]{ slider.set("Frames",-.01F); });
    opacities(snapshot(slider),0,0,0);
    normalized["parameters"][2]["default"] = 1.01;
    rejects([&]{ bind(normalized); });
    control["encoding"] = "unknown";
    normalized["parameters"][2]["default"] = .5;
    rejects([&]{ bind(normalized); });
    auto edge = slots;
    auto& last = edge["graphLayers"].back();
    last["weight"] = .5;
    auto& groups = last["visibilitySets"][0]["choices"];
    while (groups.size() < 32) groups.push_back(Json::array());
    groups.back().push_back(1);
    auto many = bind(edge);
    many.set("Frames",31);
    opacities(snapshot(many),.5,1,.5);
    groups.push_back(Json::array());
    rejects([&]{ bind(edge); });
    for (const auto& [path, value] : std::vector<std::pair<std::string,Json>>{
        {"/parameters/2/default",3},{"/graphLayers/4/blendMode","additive"},
        {"/graphLayers/4/visibilitySets",Json::array()},
        {"/graphLayers/4/visibilitySets/0/parameter","allow"},
        {"/graphLayers/4/visibilitySets/0/parameter","Hat"},
        {"/graphLayers/4/visibilitySets/1/choices",Json::parse("[[],[]]")},
        {"/graphLayers/4/visibilitySets/1/choices/1",Json::array({0})},
        {"/graphLayers/4/visibilitySets/1/choices/1",Json::array({2,2})},
        {"/graphLayers/4/visibilitySets/1/choices/1",Json::array({-1})},
        {"/graphLayers/4/visibilitySets/1/choices/1",Json::array({3})},
        {"/graphLayers/4/mask",slots["graphLayers"][0]["mask"]}}) {
        auto bad = slots;
        bad[Json::json_pointer(path)] = value;
        rejects([&]{ bind(bad); });
    }
    for (const auto& bad : {Json::array({1,1}), Json::array({2}), Json::array({64}), Json::array()}) {
        auto invalid = sparse;
        invalid["graphLayers"].back()["morphChannels"][0]["targets"] = bad;
        rejects([&]{ bind(invalid); });
    }

    for (const auto& [pointer, value] : std::vector<std::pair<std::string,Json>>{
        {"/schemaVersion",6}, {"/clipLayers",Json::array()}, {"/graphLayers",Json::array()},
        {"/graphLayers/1/id","look"}, {"/graphLayers/0/mask/0/weight",1.01}, {"/graphLayers/0/mask/0/path","head"},
        {"/graphLayers/0/graph/parameters",Json::array()}, {"/graphLayers/0/graph/schemaVersion",7},
        {"/graphLayers/0/graph/states/1/clip",100}, {"/graphLayers/3/referenceSeconds",1.1},
        {"/graphLayers/2/blendMode","multiply"}, {"/graphLayers/2/weight",-1},
        {"/graphLayers/1/weightParameter",""}, {"/graphLayers/1/weightParameter","unknown"},
        {"/graphLayers/1/weightParameter","allow"}, {"/graphLayers/1/weightParameter","pulse"},
        {"/graphLayers/1/weightParameter",.5}}) {
        auto invalid = graph;
        invalid[Json::json_pointer(pointer)] = value;
        rejects([&]{ bind(invalid); });
    }
    // A separate unmasked turntable preview uses a local timeline and an
    // additive rotor. It has no runtime history, triggers or character rig.
    LoadedAsset tool;
    tool.nodes = {{"base"},{"dial",0}};
    tool.defaultMorphWeights.resize(2);
    tool.animations = {asset.animations[0], asset.animations[2]};
    auto& rotor = tool.animations.emplace_back();
    rotor.endTime = 1;
    rotor.samplers.emplace_back().curve = {{0,1},{0,0,0,1, 0,0,1,0},4,CurveInterpolation::Linear,true};
    rotor.channels.push_back({0,1,Path::Rotation});
    auto opposite = rotor;
    opposite.samplers.front().curve.values[6] = -1;
    tool.animations.push_back(std::move(opposite));
    auto preview = AnimationStateMachine::parse(Json::parse(R"({
        "schemaVersion":7,"initial":"on","states":[{"name":"on","clip":0}],"transitions":[],"parameters":[],
        "graphLayers":[
            {"id":"offset","graph":{"schemaVersion":6,"initial":"rest","transitions":[],
             "states":[{"name":"rest","clip":0},{"name":"go","clip":1}],
             "timeline":[{"from":"rest","to":"go","afterSeconds":0.25}]}},
            {"id":"rotor","blendMode":"additive","graph":{"schemaVersion":6,"initial":"spin",
             "states":[{"name":"spin","clip":2,"loop":false},{"name":"stop","clip":3,"loop":false}],
             "transitions":[],"timeline":[{"from":"spin","to":"stop","afterSeconds":0.75,
             "startSeconds":0.75,"blendSeconds":0.5}]}},
            {"id":"mount","weight":0.5,"graph":{"schemaVersion":6,"initial":"run","states":[{"name":"run","clip":0}],"transitions":[]}},
            {"id":"brake","weight":0,"graph":{"schemaVersion":6,"initial":"stop","states":[{"name":"stop","clip":1}],"transitions":[]}}
        ]})"));
    preview.bindSkeleton(animationSkeletonPaths(tool));
    validateMaskedAnimationLayers(tool,preview.clipLayers());
    preview.advance(.5);
    NodeAnimationFrame frame;
    frame.samples = preview.samples();
    frame.clipLayers = preview.presentationClipLayers(nullptr);
    const auto pose = samplePresentedAnimationPose(tool,frame);
    near(frame.clipLayers.front().time,.25,"Timeline local boundary");
    near(frame.clipLayers.back().time,.5,"Muted graph retains its clock");
    near(pose.local[1].translation[0],5,"Rotation-only overlay preserves the dial offset");
    near(pose.local[1].rotation[2],std::sqrt(.5),"Additive local rotation");
    preview.advance(.5);
    frame.clipLayers = preview.presentationClipLayers(nullptr);
    const auto halfway = samplePresentedAnimationPose(tool,frame);
    near(std::abs(halfway.local[1].rotation[2]),1,"Antipodal half-turn samples must not cancel");
}

void invalidGraphs() {
    const auto bad = [](const std::string& path, const Json& value) {
        auto doc = gait();
        doc[Json::json_pointer(path)] = value;
        rejects([&]{ AnimationStateMachine::parse(doc); });
    };
    bad("/schemaVersion", 7);
    bad("/inertialization",true);
    bad("/inertialization",Json{{"schemaVersion",2}});
    bad("/inertialization",Json{{"schemaVersion",1},{"extra",1}});
    bad("/schemaVersion", 5);
    bad("/parameters/0/type","number");
    bad("/parameters/1/name","speed");
    bad("/parameters/2/default", 1);
    bad("/parameters/3/default", 1.2);
    bad("/parameters/4/default", true);
    bad("/states/0/blendSpace/x","ready");
    bad("/states/0/blendSpace/samples/0/duration",0);
    bad("/states/0/blendSpace/samples/0/phaseOffset",1);
    bad("/states/0/blendSpace/samples/1/x",2);
    bad("/states/1/blendSpace/samples/2/y",0);
    bad("/states/0/syncGroup","");
    bad("/states/0/loop",false);
    bad("/transitions/0/to","unknown");
    bad("/transitions/0/conditions/0/parameter","missing");
    bad("/transitions/0/conditions/0/op","!=");
    bad("/transitions/0/conditions/2/op","<");
    bad("/transitions/0/conditions/3/op","?");
    bad("/transitions/0/match","none");
    bad("/transitions/0/conditions",Json::array());
}
}

int main() {
    try {
        importedPlans();
        movementBinding();
        parametersAndSync();
        linkedParameters();
        keyedStateSampling();
        keyedCrossfade();
        transitionsAndSignals();
        geometry();
        interruptions();
        maskAndTimeline();
        conditionalExitTimes();
        parallelGraphs();
        inertialInterruptions();
        randomInertialInterruptions();
        invalidGraphs();
        std::cout << "Animation graph tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

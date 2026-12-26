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
        transitionsAndSignals();
        geometry();
        interruptions();
        maskAndTimeline();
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

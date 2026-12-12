#include "animation/PresentedPose.hpp"
#include "animation/PoseInertializer.hpp"
#include "runtime/AnimationStateMachine.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

// Each authored channel rotates about one local axis. The production sampler
// interpolates the resulting quaternion keys and mixes all active clips.
LoadedAsset skeleton(const Json& data) {
    LoadedAsset asset;
    std::map<std::string, std::uint32_t> indices;
    for (const auto& bone : data.at("bones")) {
        const auto name = bone.at("name").get<std::string>();
        const auto parent = bone.contains("parent") ?
            static_cast<int>(indices.at(bone.at("parent").get<std::string>())) : -1;
        if (!indices.emplace(name, static_cast<std::uint32_t>(asset.nodes.size())).second)
            throw std::invalid_argument("Duplicate joint");
        asset.nodes.push_back({name, parent, bone.at("offset").get<std::array<float, 3>>()});
    }
    asset.defaultMorphWeights.resize(asset.nodes.size());
    for (const auto& source : data.at("clips")) {
        AssetAnimation clip;
        clip.name = source.at("name").get<std::string>();
        const auto times = source.at("seconds").get<std::vector<float>>();
        if (times.size() < 2 || times.front() != 0 ||
            std::adjacent_find(times.begin(), times.end(), std::greater_equal<>()) != times.end())
            throw std::invalid_argument("Expected increasing key times starting at zero");
        clip.endTime = times.back();
        for (const auto& [name, values] : source.at("degrees").items()) {
            const auto joint = indices.at(name);
            const auto axis = data.at("bones").at(joint).at("axis").get<std::size_t>();
            if (axis >= 3 || values.size() != times.size()) throw std::invalid_argument("Invalid joint keys");
            AssetAnimationSampler sampler;
            sampler.inputTimes = times;
            for (float angle : values) {
                const float half = angle * 0.00872664626F;
                std::array<float, 4> rotation{0, 0, 0, std::cos(half)};
                rotation[axis] = std::sin(half);
                sampler.outputValues.push_back(rotation);
            }
            clip.channels.push_back({static_cast<std::uint32_t>(clip.samplers.size()), joint,
                                     AssetAnimationPath::Rotation});
            clip.samplers.push_back(std::move(sampler));
        }
        if (source.contains("height")) {
            for (const auto& [name, values] : source.at("height").items()) {
                const auto joint = indices.at(name);
                if (values.size() != times.size()) throw std::invalid_argument("Invalid height keys");
                AssetAnimationSampler sampler;
                sampler.inputTimes = times;
                const auto& offset = asset.nodes.at(joint).translation;
                for (float height : values)
                    sampler.outputValues.push_back({offset[0], height, offset[2], 0});
                clip.channels.push_back({static_cast<std::uint32_t>(clip.samplers.size()), joint,
                                         AssetAnimationPath::Translation});
                clip.samplers.push_back(std::move(sampler));
            }
        }
        asset.animations.push_back(std::move(clip));
    }
    return asset;
}

void replay(const Json& run) {
    const auto asset = run.contains("model") ? loadGltfAsset(run.at("model").get<std::string>()) : skeleton(run);
    const auto paths = animationSkeletonPaths(asset);
    std::map<std::string, std::size_t> joints;
    if (run.contains("joints")) {
        for (const auto& [label, path] : run.at("joints").items()) {
            const auto found = std::find(paths.begin(), paths.end(), path.get<std::string>());
            if (found == paths.end()) throw std::invalid_argument("Missing joint: " + label);
            joints.emplace(label, static_cast<std::size_t>(found - paths.begin()));
        }
    } else {
        for (std::size_t i = 0; i < asset.nodes.size(); ++i)
            joints.emplace(asset.nodes[i].name, i);
    }
    const auto root = run.contains("rootJoint") ? joints.at(run.at("rootJoint").get<std::string>()) : 0;
    const auto patches = run.value("patches", Json::object());
    auto machine = AnimationStateMachine::parse(run.at("graph"));
    machine.bindSkeleton(paths);
    PoseInertializer history;
    const int fps = run.at("fps"), frames = run.at("frames");
    if (fps < 1 || frames < 2) throw std::invalid_argument("Invalid sampling schedule");
    const auto& triggers = run.at("triggers");
    for (int index = 0; index < frames; ++index) {
        const auto key = std::to_string(index);
        if (patches.contains(key)) machine.setParameters(patches.at(key));
        const auto input = triggers.find(key);
        if (input != triggers.end()) machine.trigger(input->get<std::string>());
        const double dt = index ? 1. / fps : 0.;
        machine.advance(dt);
        NodeAnimationFrame frame;
        frame.samples = machine.samples();
        frame.clipLayers = machine.presentationClipLayers(nullptr);
        auto pose = samplePresentedAnimationPose(asset, frame);
        history.apply(asset, pose, machine.inertialization(), dt);
        Json rotations = Json::object();
        for (const auto& [label, joint] : joints)
            rotations[label] = pose.local.at(joint).rotation;
        Json samples = Json::array();
        for (const auto& s : frame.samples)
            samples.push_back({{"clip", s.clip}, {"seconds", s.time}, {"weight", s.weight}});
        std::cout << Json{{"frame", index}, {"state", machine.state()}, {"time", machine.time()},
                          {"root", pose.local.at(root).translation}, {"samples", samples},
                          {"events", machine.takeEvents()}, {"inertial", history.active()},
                          {"local", std::move(rotations)}}.dump() << '\n';
    }
}
}

int main() try {
    replay(Json::parse(std::cin));
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

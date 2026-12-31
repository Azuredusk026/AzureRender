#include "GraphPreview.hpp"
#include "animation/PresentedPose.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/PresentationRuntime.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::animator_graph {
namespace {
void validateClip(const Json& sample, const LoadedAsset& model) {
    const auto clip = sample.at("clip").get<unsigned>();
    if (clip >= model.animations.size()) throw std::invalid_argument("片段编号超出当前模型范围");
    const auto& animation = model.animations[clip];
    const double duration = animation.endTime-animation.startTime;
    const double authored = sample.value("duration",0.);
    if (authored > 0 && std::abs(authored-duration) > .0001*std::max(1.,duration))
        throw std::invalid_argument("图中的片段时长与骨骼资产不一致");
}

void trimEvents(AnimationStateMachine& machine) {
    // A graph preview must never dispatch scene scripts or audio events.
    static_cast<void>(machine.takeEvents());
}
}

GraphPreview::GraphPreview(const Json& data, const LoadedAsset* model) {
    validateEditorFields(data);
    auto& base = machines_.emplace_back(AnimationStateMachine::parse(data));
    if (model) base.bindLayerModel(*model);
    for (const auto& parameter : data.at("parameters"))
        values_[parameter.at("name").get<std::string>()] = parameter.value("default", Json(false));

    rates_.resize(layerCount(data));
    clips_.resize(rates_.size());
    independentSpeed_.resize(rates_.size());
    for (std::size_t i = 0; i < rates_.size(); ++i) {
        const auto& graph = graphAt(data,i);
        for (const auto& state : graph.at("states")) {
            const auto name = state.at("name").get<std::string>();
            const auto rate = state.value("editorPlaybackRate",1.);
            rates_[i].emplace(name,rate);
            if (rate != 1.) independentSpeed_[i] = true;
            if (state.contains("blendSpace")) {
                for (const auto& point : state.at("blendSpace").at("samples"))
                    clips_[i][name].insert(point.at("clip").get<unsigned>());
            } else clips_[i][name].insert(state.at("clip").get<unsigned>());
            if (!model) continue;
            validateClip(state,*model);
            if (state.contains("blendSpace"))
                for (const auto& point : state.at("blendSpace").at("samples")) validateClip(point,*model);
        }
        if (!i) continue;
        // Child frames expose samples but not their blend clocks. The same native v6
        // evaluator provides the exact preview clock and per-state audition speed.
        auto child = graph;
        child["parameters"] = data.at("parameters");
        machines_.push_back(AnimationStateMachine::parse(child));
    }
    local_.resize(machines_.size());
    sample(model);
}

void GraphPreview::setInputs(const Json& patch) {
    // Root validation also enforces any visibility-selector restrictions.
    for (auto& machine : machines_) machine.setParameters(patch);
    for (const auto& [name,value] : patch.items())
        if (!machines_.front().parameterMatches(name,"trigger")) values_[name] = value;
}

void GraphPreview::advance(double seconds, const LoadedAsset* model) {
    if (!std::isfinite(seconds) || seconds < 0 || seconds > 10) throw std::invalid_argument("预览步长无效");
    for (std::size_t i = 0; i < machines_.size(); ++i) {
        auto& machine = machines_[i];
        machine.advance(seconds, rates_[i].at(machine.state()));
        trimEvents(machine);
    }
    sample(model);
}

float GraphPreview::destinationWeight(std::size_t index, const std::string& state,
                                      const std::vector<AnimationClipSample>& samples) const {
    // For v6/v7 PresentationRuntime sets frame.blend to 1 when it publishes
    // the dominant clip. The real transition survives in the weighted samples.
    if (index >= clips_.size() || samples.empty()) return 1.F;
    const auto it = clips_[index].find(state);
    if (it == clips_[index].end()) return 1.F;
    if (it->second.size() == 1)
        return it->second.count(samples.back().clip) ? samples.back().weight : 0.F;
    float weight = 0;
    for (const auto& sample : samples)
        if (it->second.count(sample.clip)) weight += sample.weight;
    return std::clamp(weight,0.F,1.F);
}

void GraphPreview::sample(const LoadedAsset* model) {
    const auto& base = machines_.front();
    NodeAnimationFrame frame;
    frame.clip = base.clip();
    frame.loop = base.loop();
    frame.time = base.time();
    frame.samples = base.samples();
    frame.clipLayers = base.clipLayers();
    for (std::size_t i = 0; i < machines_.size(); ++i) {
        const auto& machine = machines_[i];
        auto& clock = local_[i];
        clock = {machine.state(), machine.time(), machine.blend(), 1.F};
        if (!i) continue;
        auto& layer = frame.clipLayers.at(i-1);
        clock.weight = layer.effectiveWeight();
        if (independentSpeed_[i]) {
            layer.state = clock.state;
            layer.time = clock.time;
            layer.samples = machine.samples();
        } else {
            clock.state = layer.state;
            clock.time = layer.time;
            if (machine.state() != layer.state || std::abs(machine.time()-layer.time) > 1e-6)
                clock.blend = destinationWeight(i,layer.state,layer.samples);
        }
    }
    if (model) pose_ = samplePresentedAnimationPose(*model,frame).nodeWorldMatrices;
}

void GraphPreview::observePlay(EditorSession& session, const std::string& node, const std::string& reference) {
    live = false;
    if (!session.playing() || node.empty()) return;
    running = false;
    auto* presentation = session.presentation();
    auto* runtime = session.runtime();
    if (!presentation || !runtime) return;
    const auto* animator = runtime->world().tryGet<game::Animator>(runtime->entity(node));
    if (!animator || !animator->enabled || animator->asset != reference) return;
    for (const auto& frame : presentation->animations()) {
        if (frame.node != node) continue;
        playback_.clear();
        const float progress = destinationWeight(0,animator->state,frame.samples);
        const double time = progress > 0 && !frame.samples.empty() ? frame.samples.back().time : frame.time;
        playback_.push_back({animator->state,time,progress,1.F});
        for (const auto& layer : frame.clipLayers) {
            const float blend = destinationWeight(playback_.size(),layer.state,layer.samples);
            playback_.push_back({layer.state,layer.time,blend,layer.effectiveWeight()});
        }
        live = true;
        break;
    }
}
}

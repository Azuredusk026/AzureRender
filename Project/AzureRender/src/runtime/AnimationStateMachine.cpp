#include "runtime/AnimationStateMachine.hpp"
#include "animation/LayerPathCache.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
namespace azurerender {
namespace {
constexpr std::size_t maxClipLayers = 8;

struct StateMachineClipLayer : AnimationClipLayer {
    std::set<std::string> restartOn;
    std::string timeParameter;
    std::string weightParameter;
    std::vector<std::string> subtreeRoots;
};

// The machine creates every layer definition. Render frames expose only its sampling data.
const std::set<std::string>& restartStates(const AnimationClipLayerFrame& frame) {
    return static_cast<const StateMachineClipLayer&>(*frame.layer).restartOn;
}

void requireFields(const nlohmann::json& object, std::initializer_list<std::string_view> allowed) {
    if (!object.is_object()) throw std::invalid_argument("Expected an animation layer object");
    for (const auto& item : object.items())
        if (std::find(allowed.begin(), allowed.end(), item.key()) == allowed.end())
            throw std::invalid_argument("Unsupported animation layer field: " + item.key());
}

float layerWeight(const nlohmann::json& object) {
    if (object.contains("weight") && !object.at("weight").is_number())
        throw std::invalid_argument("Expected a numeric animation weight");
    const double weight = object.value("weight", 1.);
    if (!(weight >= 0 && weight <= 1)) throw std::invalid_argument("Expected animation weight in [0,1]");
    return static_cast<float>(weight);
}

void readMorphChannels(const nlohmann::json& rows, AnimationClipLayer& layer) {
    if (!rows.is_array() || rows.empty() || rows.size() > 4096)
        throw std::invalid_argument("Expected one to 4096 animation morph masks: " + layer.id);
    const auto index = [&](const nlohmann::json& value, std::uint32_t maximum) {
        if (!value.is_number_integer() || value.get<std::int64_t>() < 0 || value.get<std::uint64_t>() > maximum)
            throw std::invalid_argument("Invalid animation morph mask index: " + layer.id);
        return value.get<std::uint32_t>();
    };
    std::set<std::uint32_t> clips;
    for (const auto& binding : layer.graphClips) clips.insert(binding.clip);
    for (const auto& row : rows) {
        requireFields(row, {"clip", "node", "targets"});
        const auto clip = index(row.at("clip"), UINT32_MAX), node = index(row.at("node"), UINT32_MAX);
        const auto& targets = row.at("targets");
        if (!clips.count(clip) || !targets.is_array() || targets.empty() || targets.size() > 64)
            throw std::invalid_argument("Invalid animation morph clip or target list: " + layer.id);
        std::uint64_t mask = 0;
        for (const auto& target : targets) {
            const auto bit = std::uint64_t{1} << index(target, 63);
            if (mask & bit) throw std::invalid_argument("Duplicate animation morph target: " + layer.id);
            mask |= bit;
        }
        if (!layer.morphChannels.emplace(std::make_pair(clip,node),mask).second)
            throw std::invalid_argument("Duplicate animation morph mask: " + layer.id);
    }
}
}

AnimationStateMachine AnimationStateMachine::parse(const nlohmann::json& document) {
    const auto version=document.at("schemaVersion");
    if (!version.is_number_integer() || version < 1 || version > 7)
        throw std::invalid_argument("Unsupported animation graph version");
    if ((version == 7) != document.contains("graphLayers") || (version == 7 && document.contains("clipLayers")))
        throw std::invalid_argument("Animation graph version seven requires graphLayers and excludes clipLayers");
    const bool hasTimeline = version >= 3;
    AnimationStateMachine machine;
    machine.layered_ = version == 7;
    if (document.contains("inertialization")) {
        const auto& settings = document.at("inertialization");
        if (version < 6 || !settings.is_object() || settings.size() != 1 ||
            !settings.contains("schemaVersion") || !settings.at("schemaVersion").is_number_integer() ||
            settings.at("schemaVersion") != 1)
            throw std::invalid_argument("Expected inertialization version 1 on animation graph version six or later");
        machine.inertia_.enabled = true;
    }
    machine.graph_ = AnimationGraph(document);
    machine.queueInterruptions_ = version < 6;
    if (!hasTimeline && document.contains("timeline")) throw std::invalid_argument("Timeline requires animation graph version three or later");
    if (version < 4 && (document.contains("signals") || document.contains("branches")))
        throw std::invalid_argument("Signals require animation graph version four or later");
    if (version < 5 && document.contains("clipLayers"))
        throw std::invalid_argument("Clip layers require animation graph version five or later");
    if (version == 5 || document.contains("clipLayers")) {
        const auto& rows = document.at("clipLayers");
        if (!rows.is_array() || rows.empty() || rows.size() > maxClipLayers)
            throw std::invalid_argument("Expected one to eight named clip layers");
        std::set<std::string> ids;
        for (const auto& row : rows) {
            auto layer = std::make_shared<StateMachineClipLayer>();
            layer->id = row.at("id").get<std::string>();
            const auto& clip = row.at("clip");
            layer->weight = row.value("weight", 1.F);
            layer->rate = row.value("rate", 1.0);
            layer->loop = row.value("loop", true);
            if (row.contains("timeParameter")) {
                layer->timeParameter = row.at("timeParameter").get<std::string>();
                if (layer->timeParameter.empty() || layer->timeParameter.size() > 64 || layer->loop ||
                    row.contains("restartOn"))
                    throw std::invalid_argument("A keyed clip layer needs a nonlooping, independently held time");
            }
            const auto blendMode = row.value("blendMode", std::string("override"));
            if (blendMode == "additive") layer->blendMode = AnimationClipLayerBlend::Additive;
            else if (blendMode != "override") throw std::invalid_argument("Unknown animation clip layer blend mode");
            if (row.contains("referenceSeconds")) {
                if (layer->blendMode != AnimationClipLayerBlend::Additive)
                    throw std::invalid_argument("A reference time requires an additive animation clip layer");
                layer->referenceSeconds = row.at("referenceSeconds").get<float>();
                if (!std::isfinite(layer->referenceSeconds) || layer->referenceSeconds < 0)
                    throw std::invalid_argument("Invalid additive animation clip layer reference time");
            }
            if (layer->id.empty() || !ids.insert(layer->id).second || !clip.is_number_integer() ||
                clip.get<std::int64_t>() < 0 || clip.get<std::uint64_t>() > UINT32_MAX ||
                !std::isfinite(layer->weight) || layer->weight < 0 || layer->weight > 1 ||
                !std::isfinite(layer->rate) || layer->rate < 0)
                throw std::invalid_argument("Invalid or duplicate animation clip layer");
            layer->clip = clip.get<std::uint32_t>();
            const auto& bones = row.at("bones");
            if (!bones.is_array() || bones.empty() || bones.size() > 256)
                throw std::invalid_argument("Expected a bounded animation clip layer bone mask");
            std::set<std::string> mask;
            for (const auto& bone : bones) {
                auto path = bone.get<std::string>();
                if (path.empty() || !mask.insert(path).second)
                    throw std::invalid_argument("Invalid or duplicate animation clip layer bone");
                layer->bones.push_back(std::move(path));
            }
            if (row.contains("includeDescendants") && version < 6)
                throw std::invalid_argument("Hierarchical clip layer masks require animation graph version six");
            if (row.value("includeDescendants", false)) layer->subtreeRoots = layer->bones;
            if (row.contains("restartOn")) {
                const auto& states = row.at("restartOn");
                if (!states.is_array()) throw std::invalid_argument("Layer restartOn must be an array of states");
                for (const auto& state : states) {
                    if (!state.is_string() || state.get_ref<const std::string&>().empty() ||
                        !layer->restartOn.insert(state.get_ref<const std::string&>()).second)
                        throw std::invalid_argument("Invalid or duplicate animation layer restart state");
                }
            }
            machine.clipLayers_.push_back({std::move(layer)});
        }
    }
    for (const auto& frame : machine.clipLayers_)
        for (const auto& state : restartStates(frame))
            if (!machine.graph_.hasState(state))
                throw std::invalid_argument("Unknown animation layer restart state: " + state);
    if (document.contains("eventTracks")) {
        const auto& tracks = document.at("eventTracks");
        if (!tracks.is_array()) throw std::invalid_argument("Animation event tracks must be an array");
        std::set<std::uint32_t> usedClips;
        for (const auto& state : document.at("states")) usedClips.insert(state.at("clip").get<std::uint32_t>());
        for (const auto& row : tracks) {
            const auto& index = row.at("clip");
            const auto duration = row.at("duration").get<double>();
            if (!index.is_number_integer() || index.get<std::int64_t>() < 0 ||
                index.get<std::uint64_t>() > UINT32_MAX || !std::isfinite(duration) || duration <= 0)
                throw std::invalid_argument("Invalid animation event track clip or duration");
            const auto clip = index.get<std::uint32_t>();
            const auto& events = row.at("events");
            if (!usedClips.count(clip) || !events.is_array() || events.empty() || events.size() > 4096)
                throw std::invalid_argument("Animation events require a bound clip and a bounded event track");
            EventTrack track{duration, {}};
            double time = -1;
            std::int64_t ordinal = -1;
            for (const auto& event : events) {
                const auto at = event.at("seconds").get<double>();
                const auto sourceTime = event.at("sourceSeconds").get<double>();
                const auto& order = event.at("ordinal");
                const auto& name = event.at("name").get_ref<const std::string&>();
                const auto& source = event.at("source").get_ref<const std::string&>();
                const auto& payload = event.at("data");
                if (!std::isfinite(at) || at < 0 || at > duration || !std::isfinite(sourceTime) ||
                    sourceTime < 0 || !order.is_number_integer() || order.get<std::int64_t>() <= ordinal ||
                    at < time || name.empty() || source.empty() || !event.at("intParameter").is_number_integer() ||
                    !std::isfinite(event.at("floatParameter").get<double>()) ||
                    (!payload.is_string() && !payload.is_null()) || !event.at("objectReferenceParameter").is_object() ||
                    !event.at("messageOptions").is_number_integer())
                    throw std::invalid_argument("Invalid or out-of-order animation event");
                time = at;
                ordinal = order.get<std::int64_t>();
                // The scripting bridge carries dense arrays in both languages.
                track.events.push_back({at, nlohmann::json::array({name, source, ordinal, sourceTime,
                    event.at("intParameter"), event.at("floatParameter"),
                    payload.is_null() ? nlohmann::json("") : payload, payload.is_string(),
                    event.at("objectReferenceParameter").dump(), event.at("messageOptions")})});
            }
            if (!machine.eventTracks_.emplace(clip, std::move(track)).second)
                throw std::invalid_argument("Duplicate animation event track for a clip");
        }
    }
    machine.select(document.at("initial").get<std::string>());
    const auto checkedEdge = [&](const nlohmann::json& transition, const std::string& from, double after) {
        TimedTransition next{transition.at("to").get<std::string>(), after,
            transition.value("blendSeconds", 0.0), transition.value("startSeconds", 0.0), false};
        if (!machine.graph_.hasState(from) || !machine.graph_.hasState(next.to) ||
            !std::isfinite(next.afterSeconds) || next.afterSeconds < 0 ||
            !std::isfinite(next.startSeconds) || next.startSeconds < 0 ||
            !std::isfinite(next.blendSeconds) || next.blendSeconds < 0 || next.blendSeconds > 10)
            throw std::invalid_argument("Invalid timed animation transition");
        return next;
    };
    if (hasTimeline && (version < 5 || document.contains("timeline"))) {
        const auto& timeline = document.at("timeline");
        if (!timeline.is_array()) throw std::invalid_argument("Animation timeline must be an array");
        for (const auto& transition : timeline) {
            const auto from = transition.at("from").get<std::string>();
            auto next = checkedEdge(transition, from, transition.at("afterSeconds").get<double>());
            next.publishState = transition.value("publishState", false);
            if (next.publishState && (next.afterSeconds == 0 || machine.graph_.loop(from)))
                throw std::invalid_argument("Published animation completion requires a non-looping state and a positive duration");
            if (!machine.timeline_.emplace(from, std::move(next)).second)
                throw std::invalid_argument("Duplicate timed animation transition");
        }
        std::set<std::string> visited;
        for (const auto& edge : machine.timeline_) {
            std::set<std::string> chain;
            auto next = machine.timeline_.find(edge.first);
            while (next != machine.timeline_.end() && visited.count(next->first) == 0) {
                if (!chain.insert(next->first).second) throw std::invalid_argument("Animation timeline contains a cycle");
                next = machine.timeline_.find(next->second.to);
            }
            visited.merge(chain);
        }
    }
    if (version == 4 || (version >= 5 && (document.contains("signals") || document.contains("branches")))) {
        const auto& signals = document.at("signals");
        const auto& branches = document.at("branches");
        if (!signals.is_array() || signals.empty() || !branches.is_array())
            throw std::invalid_argument("Expected declared animation signals and branches");
        for (const auto& value : signals) {
            const auto name = value.get<std::string>();
            if (name.empty() || machine.graph_.hasState(name) || !machine.signals_.insert(name).second)
                throw std::invalid_argument("Invalid or duplicate animation signal");
        }
        for (const auto& row : branches) {
            const auto from = row.at("from").get<std::string>();
            const auto next = checkedEdge(row, from, row.value("afterSeconds", 0.0));
            const auto& enabled = row.at("signals");
            if (next.to == from || !enabled.is_array() || enabled.empty())
                throw std::invalid_argument("Expected a distinct branch target and an animation signal");
            auto& choices = machine.branches_[from];
            const bool once = row.value("once", false);
            for (const auto& value : enabled) {
                const auto name = value.get<std::string>();
                if (!machine.signals_.count(name) || !choices.emplace(name, Branch{next, once}).second)
                    throw std::invalid_argument("Undeclared or overlapping animation branch signal");
            }
        }
    }
    if (machine.layered_) machine.readGraphLayers(document);
    return machine;
}

namespace {
AnimationVisibilitySet readVisibilitySet(const nlohmann::json& row, std::set<std::uint32_t>& claimed) {
    requireFields(row, {"parameter", "choices", "encoding"});
    const auto& choices = row.at("choices");
    if (!choices.is_array() || choices.size() < 2 || choices.size() > 32)
        throw std::invalid_argument("Expected two to 32 visibility choices");
    AnimationVisibilitySet set;
    set.parameter = row.at("parameter").get<std::string>();
    set.choiceCount = static_cast<std::uint32_t>(choices.size());
    std::map<std::uint32_t, std::uint32_t> members;
    for (std::uint32_t i = 0; i < set.choiceCount; ++i) {
        const auto& group = choices[i];
        if (!group.is_array() || group.size() > 4096)
            throw std::invalid_argument("Invalid visibility group: " + set.parameter);
        const auto bit = std::uint32_t{1} << i;
        for (const auto& node : group) {
            if (!node.is_number_integer() || node.get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max())
                throw std::invalid_argument("Invalid visibility node: " + set.parameter);
            auto& mask = members[node.get<std::uint32_t>()];
            if ((mask & bit) || members.size() > 4096)
                throw std::invalid_argument("Duplicate or excessive visibility nodes: " + set.parameter);
            mask |= bit;
        }
    }
    if (members.empty()) throw std::invalid_argument("Empty visibility set: " + set.parameter);
    for (const auto& member : members) {
        if (!claimed.insert(member.first).second)
            throw std::invalid_argument("Overlapping visibility sets: " + set.parameter);
        set.members.push_back(member);
    }
    return set;
}
}

void AnimationStateMachine::readGraphLayers(const nlohmann::json& document) {
    const auto& rows = document.at("graphLayers");
    if (!rows.is_array() || rows.empty() || rows.size() >= maxClipLayers)
        throw std::invalid_argument("Expected one to seven graphs above the base graph");
    std::set<std::string> ids;
    std::set<std::uint32_t> claimed;
    for (const auto& row : rows) {
        requireFields(row, {"id", "weight", "weightParameter", "blendMode", "referenceSeconds",
                            "mask", "morphChannels", "visibilitySets", "graph"});
        auto layer = std::make_shared<StateMachineClipLayer>();
        layer->id = row.at("id").get<std::string>();
        if (layer->id.empty() || layer->id.size() > 128 || !ids.insert(layer->id).second)
            throw std::invalid_argument("Invalid or duplicate animation graph layer: " + layer->id);
        layer->weight = layerWeight(row);
        if (row.contains("weightParameter")) {
            const auto name = row.at("weightParameter").get<std::string>();
            if (name.empty() || name.size() > 64 || !graph_.parameterMatches(name, "float"))
                throw std::invalid_argument("Layer weight requires a declared float input: " + layer->id);
            layer->weightParameter = name;
        }
        const auto mode = row.value("blendMode", std::string("override"));
        if (mode == "additive") {
            layer->blendMode = AnimationClipLayerBlend::Additive;
            if (row.contains("referenceSeconds") && !row.at("referenceSeconds").is_number())
                throw std::invalid_argument("Expected a numeric additive reference: " + layer->id);
            layer->referenceSeconds = row.value("referenceSeconds", 0.F);
            if (!std::isfinite(layer->referenceSeconds) || layer->referenceSeconds < 0)
                throw std::invalid_argument("Invalid additive reference: " + layer->id);
        } else if (mode != "override" || row.contains("referenceSeconds"))
            throw std::invalid_argument("Invalid blend mode or reference: " + layer->id);
        if (row.contains("visibilitySets")) {
            const auto& sets = row.at("visibilitySets");
            if (mode != "override" || !sets.is_array() || sets.empty() || sets.size() > 32)
                throw std::invalid_argument("Expected one to 32 visibility sets on an override layer: " + layer->id);
            for (const auto& item : sets) {
                auto set = readVisibilitySet(item, claimed);
                const auto encoding = item.value("encoding", std::string("index"));
                if ((encoding != "index" && encoding != "normalized") ||
                    !graph_.parameterMatches(set.parameter, encoding == "index" ? "int" : "float"))
                    throw std::invalid_argument("Invalid visibility selector type or encoding: " + set.parameter);
                auto& input = graph_.parameters_.at(set.parameter);
                if (input.choiceCount)
                    throw std::invalid_argument("Repeated visibility parameter: " + set.parameter);
                input.choiceCount = set.choiceCount;
                std::visit([&](auto value) { input.checked(set.parameter, value); }, input.value);
                layer->visibilitySets.push_back(std::move(set));
            }
        }
        if (row.contains("mask")) {
            const auto& mask = row.at("mask");
            if (!mask.is_array() || mask.empty() || mask.size() > 4096)
                throw std::invalid_argument("Expected one to 4096 weighted paths: " + layer->id);
            std::set<std::string> seen;
            for (const auto& entry : mask) {
                requireFields(entry, {"path", "weight"});
                const auto path = entry.at("path").get<std::string>();
                if (path.empty() || !seen.insert(path).second)
                    throw std::invalid_argument("Invalid or duplicate weighted path: " + path);
                layer->bones.push_back(path);
                layer->boneWeights.push_back(layerWeight(entry));
            }
        }
        auto child = row.at("graph");
        requireFields(child, {"schemaVersion", "initial", "states", "transitions", "timeline"});
        if (child.at("schemaVersion") != 6)
            throw std::invalid_argument("Expected a version six subgraph: " + layer->id);
        child["parameters"] = document.at("parameters");
        auto& machine = graphLayers_.emplace_back(parse(child));
        machine.layered_ = true;
        machine.inertia_.enabled = inertia_.enabled;
        // Validate dormant states too, before a late transition can reach the renderer.
        for (const auto& state : child.at("states")) {
            layer->graphClips.push_back({state.at("clip").get<std::uint32_t>(), 0, 1, true, state.value("duration", 0.)});
            if (state.contains("blendSpace"))
                for (const auto& point : state.at("blendSpace").at("samples"))
                    layer->graphClips.push_back({point.at("clip").get<std::uint32_t>(), 0, 1, true,
                                                 point.at("duration").get<double>()});
        }
        if (row.contains("morphChannels")) readMorphChannels(row.at("morphChannels"), *layer);
        layer->clip = machine.clip();
        clipLayers_.push_back({std::move(layer)});
        refreshLayerFrame(clipLayers_.size() - 1);
    }
}

void AnimationStateMachine::setLinkedParameters(
        const std::vector<std::reference_wrapper<AnimationStateMachine>>& group, const nlohmann::json& values) {
    if (group.empty() || !values.is_object()) throw std::invalid_argument("Expected linked animation inputs");
    auto& source = group.front().get().graph_;
    // Resolve every destination before publishing any input. Copy only the
    // named values so renderer-local controls and unconsumed triggers survive.
    std::vector<std::pair<AnimationGraph::Parameter*, const AnimationGraph::Parameter*>> copies;
    for (const auto& member : group) {
        auto& graph = member.get().graph_;
        if (!graph.typedInputs()) throw std::invalid_argument("Linked animators require typed parameters");
        if (&graph == &source) continue;
        for (const auto& [name, value] : values.items()) {
            const auto& input = source.parameter(name);
            if (graph.parameter(name).type != input.type)
                throw std::invalid_argument("Linked animation parameter type mismatch: " + name);
            auto& target = graph.parameters_.at(name);
            if (target.choiceCount) target.checked(name, value);
            copies.emplace_back(&target, &input);
        }
    }
    source.setParameters(values);
    for (const auto& [target, input] : copies) target->value = input->value;
}

void AnimationStateMachine::refreshLayerFrame(std::size_t index) {
    auto& frame = clipLayers_[index];
    const auto& child = graphLayers_[index];
    const auto& input = static_cast<const StateMachineClipLayer&>(*frame.layer).weightParameter;
    if (!input.empty())
        frame.gain = std::clamp(std::get<float>(graph_.parameter(input).value), 0.F, 1.F);
    frame.selections.clear();
    for (const auto& set : frame.layer->visibilitySets)
        frame.selections.push_back(graph_.parameter(set.parameter).selection());
    frame.time = child.time();
    frame.state = child.state();
    frame.samples = child.samples();
    frame.generation = child.inertia_.generation;
    frame.interruptionSeconds = child.inertia_.duration;
}

namespace {
void bindLayerPaths(std::vector<AnimationClipLayerFrame>& layers, const std::vector<std::string>& paths) {
    const std::set<std::string> skeleton(paths.begin(), paths.end());
    const bool duplicates = skeleton.size() != paths.size();
    if (skeleton.count("") || (duplicates && layers.front().layer->graphClips.empty()))
        throw std::invalid_argument("Ambiguous animation skeleton paths");
    for (auto& frame : layers) {
        const auto& source = static_cast<const StateMachineClipLayer&>(*frame.layer);
        if (!source.graphClips.empty()) {
            auto layer = std::make_shared<StateMachineClipLayer>(source);
            layer->nodeWeights.assign(paths.size(), source.bones.empty() ? 1.F : 0.F);
            for (std::size_t i = 0; i < source.bones.size(); ++i) {
                const auto found = std::find(paths.begin(), paths.end(), source.bones[i]);
                if (found == paths.end()) throw std::invalid_argument("Unknown animation mask bone: " + source.bones[i]);
                if (duplicates && std::find(found + 1, paths.end(), source.bones[i]) != paths.end())
                    throw std::invalid_argument("Ambiguous animation mask bone: " + source.bones[i]);
                layer->nodeWeights[found - paths.begin()] = source.boneWeights[i];
            }
            frame.layer = std::move(layer);
            continue;
        }
        const auto& roots = source.subtreeRoots.empty() ? source.bones : source.subtreeRoots;
        for (const auto& root : roots)
            if (!skeleton.count(root)) throw std::invalid_argument("Unknown animation mask bone: " + root);
        if (source.subtreeRoots.empty()) continue;
        auto layer = std::make_shared<StateMachineClipLayer>(source);
        std::set<std::string> mask(roots.begin(), roots.end());
        for (const auto& root : roots) {
            const auto prefix = root + "/";
            for (auto it = skeleton.lower_bound(prefix); it != skeleton.end() &&
                     it->compare(0, prefix.size(), prefix) == 0; ++it)
                mask.insert(*it);
        }
        layer->bones.assign(mask.begin(), mask.end());
        frame.layer = std::move(layer);
    }
}
}

void AnimationStateMachine::bindSkeleton(const std::vector<std::string>& paths) {
    if (clipLayers_.empty()) return;
    auto layers = clipLayers_;
    bindLayerPaths(layers, paths);
    clipLayers_.swap(layers);
}

void AnimationStateMachine::bindLayerModel(const LoadedAsset& model) {
    if (clipLayers_.empty()) return;
    auto layers = clipLayers_;
    bindLayerPaths(layers, animationLayerPaths(model));
    validateMaskedAnimationLayers(model, layers);
    clipLayers_.swap(layers);
}

void AnimationStateMachine::select(const std::string& state, double blendSeconds) {
    if (!std::isfinite(blendSeconds) || blendSeconds < 0 || blendSeconds > 10) throw std::invalid_argument("Invalid crossfade duration");
    if (signals_.count(state)) {
        signal_ = state;
        freshSignal_ = true;
        return;
    }
    if (!graph_.hasState(state)) throw std::invalid_argument("Unknown animation state: " + state);
    signal_.clear();
    freshSignal_ = false;
    selectState(state, blendSeconds);
}
void validateAnimationClipLayerTimes(const nlohmann::json& layerTimes) {
    if (!layerTimes.is_object() || layerTimes.size() > maxClipLayers)
        throw std::invalid_argument("Expected up to eight named clip layer times");
    for (const auto& [name, time] : layerTimes.items()) {
        if (!time.is_number() || !std::isfinite(time.get<double>()) ||
            time.get<double>() < 0 || time.get<double>() > 600)
            throw std::invalid_argument("Invalid clip layer time: " + name);
    }
}

std::vector<AnimationClipLayerFrame> AnimationStateMachine::presentationClipLayers(
        const nlohmann::json* layerTimes) const {
    if (layerTimes) validateAnimationClipLayerTimes(*layerTimes);
    auto result = clipLayers_;
    for (auto& frame : result) {
        const auto& name = static_cast<const StateMachineClipLayer&>(*frame.layer).timeParameter;
        if (!name.empty()) frame.time = layerTimes ? layerTimes->value(name, 0.0) : 0.0;
    }
    return result;
}

void AnimationStateMachine::playFromStart(const std::string& state, const nlohmann::json& parameters) {
    if (!graph_.hasState(state)) throw std::invalid_argument("Unknown animation state: " + state);
    graph_.setParameters(parameters); // Validates the whole batch before changing any inputs.
    signal_.clear();
    freshSignal_ = false;
    pending_.clear();
    pendingDuration_ = 0;
    eventQueue_.clear();
    selectState(state, 0, true);
}

void AnimationStateMachine::selectState(const std::string& state, double blendSeconds, bool restart) {
    if (!restart && state_ == state) { pending_.clear(); return; }
    if (!restart && queueInterruptions_ && blend() < 1 && !previous_.empty()) {
        pending_ = state;
        pendingDuration_ = blendSeconds;
        return;
    }
    if (inertia_.enabled) {
        ++inertia_.generation;
        // Layered graphs keep their live crossfade samples, including morphs.
        // Only an interrupted fade needs the displayed velocity correction.
        inertia_.duration = !layered_ || blend() < 1 ? blendSeconds : 0;
        if (!layered_) blendSeconds = 0;
    }
    graph_.enter(state, blendSeconds);
    previous_ = restart ? std::string{} : state_;
    previousTime_ = restart ? 0 : time_;
    duration_ = blendSeconds;
    elapsed_ = 0;
    state_ = state;
    time_ = 0;
    eventEntry_ = true;
    for (auto& frame : clipLayers_)
        if (restartStates(frame).count(state_)) frame.time = 0;
}
void AnimationStateMachine::gatherEvents(double from, double to) {
    if (eventTracks_.empty()) return;
    const bool entering = eventEntry_;
    eventEntry_ = false;
    const auto found = eventTracks_.find(clip());
    if (found == eventTracks_.end()) return;
    const auto& track = found->second;
    const double first = loop() ? std::floor(from / track.duration) : 0.0;
    const double last = loop() ? std::floor(to / track.duration) : 0.0;
    if (!std::isfinite(to) || !std::isfinite(first) || !std::isfinite(last) ||
        last - first > 4096 || last > 9007199254740991.0)
        throw std::invalid_argument("Animation event clock exceeds its playback range");
    for (std::size_t index = 0; index <= static_cast<std::size_t>(last - first); ++index) {
        const double offset = (first + static_cast<double>(index)) * track.duration;
        for (const auto& event : track.events) {
            const double at = offset + event.seconds;
            if (at > to) break;
            if (at < from || (at == from && !entering)) continue;
            if (eventQueue_.size() >= 4096) throw std::runtime_error("Animation event queue has not been consumed");
            auto data = event.data;
            data.push_back(state_);
            data.push_back(at);
            data.push_back(event.seconds);
            data.push_back(clip());
            eventQueue_.push_back(std::move(data));
        }
    }
}
bool AnimationStateMachine::advance(double delta, double playbackRate, std::optional<double> speed) {
    if (!std::isfinite(delta) || delta < 0) throw std::invalid_argument("Invalid animation time delta");
    if (!std::isfinite(playbackRate)||playbackRate<0)throw std::invalid_argument("Invalid animation playback rate");
    const double layerDelta = delta;
    if (time_ + delta * playbackRate > std::numeric_limits<float>::max())
        throw std::invalid_argument("Animation graph clock is out of range");
    for (const auto& frame : clipLayers_)
        if (frame.time + layerDelta * (layered_ ? playbackRate : frame.layer->rate) > std::numeric_limits<float>::max())
            throw std::invalid_argument("Animation clip layer clock is out of range");
    for (auto& child : graphLayers_) child.graph_.snapshotInputs(graph_);
    graph_.bindSpeed(speed);
    bool publishState = false;
    if (!graph_.typedInputs()) {
        if (const auto edge = graph_.transition(state_))
            selectState(edge->to, edge->blendSeconds);
    }
    const auto tick = [&](double step) {
        const auto nextTime = time_ + step * playbackRate;
        gatherEvents(time_, nextTime);
        time_ = nextTime;
        previousTime_ += step * playbackRate;
        elapsed_ += step;
        graph_.advance(step * playbackRate, time_, blend(), step);
        for (auto& frame : clipLayers_)
            if (!restartStates(frame).empty()) frame.time += step * frame.layer->rate;
    };
    if (!pending_.empty() && elapsed_ + delta >= duration_) {
        const auto step = std::min(delta, std::max(0.0, duration_ - elapsed_));
        tick(step);
        elapsed_ = std::max(elapsed_, duration_);
        delta -= step;
        const auto state = pending_;
        pending_.clear();
        selectState(state, pendingDuration_);
    }
    // Traverse the authored boundaries within this frame. Blend durations use wall time;
    // thresholds and start offsets use the source clip clock.
    std::size_t traversed = 0;
    bool checkInputs = graph_.typedInputs();
    while (pending_.empty()) {
        const TimedTransition* transition = nullptr;
        double wait = std::numeric_limits<double>::infinity();
        bool consume = false;
        const auto consider = [&](const TimedTransition& next, bool once) {
            const double clipWait = std::max(0.0, next.afterSeconds - time_);
            const double exitWait = clipWait == 0 ? 0 : (playbackRate == 0
                ? std::numeric_limits<double>::infinity() : clipWait / playbackRate);
            const double ready = queueInterruptions_ ? std::max(exitWait, duration_ - elapsed_) : exitWait;
            if (ready <= wait) {
                transition = &next;
                wait = ready;
                consume = once;
            }
        };
        if (const auto edge = timeline_.find(state_); edge != timeline_.end())
            consider(edge->second, false);
        if (!signal_.empty()) {
            const auto branches = branches_.find(state_);
            if (branches != branches_.end()) {
                const auto edge = branches->second.find(signal_);
                if (edge != branches->second.end() && (!edge->second.once || freshSignal_))
                    consider(edge->second.transition, edge->second.once);
            }
        }
        // Evaluate typed parameters once on the entry state. Never consume a
        // deferred trigger past an earlier unconditional timeline/branch exit.
        if (checkInputs) {
            checkInputs = false;
            double until = time_ + delta * playbackRate;
            if (transition) until = std::min(until, std::max(time_, transition->afterSeconds));
            if (const auto edge = graph_.transition(state_, time_, until)) {
                if (edge->afterSeconds > time_) {
                    const auto step = std::min(delta, (edge->afterSeconds - time_) / playbackRate);
                    tick(step);
                    delta -= step;
                }
                selectState(edge->to, edge->blendSeconds);
                time_ = edge->startSeconds;
                publishState = true;
                continue;
            }
        }
        const auto tolerance = transition && transition->publishState ? 1e-9 : 0.0;
        if (!transition || wait > delta + tolerance) break;
        if (++traversed > 2 * graph_.size())
            throw std::runtime_error("Animation branch limit exceeded in one frame");
        const auto step = std::min(wait, delta);
        tick(step);
        // A timed exit can interrupt an active layered crossfade. Preserve its
        // actual progress for the per-layer inertialization request.
        if (!layered_) elapsed_ = std::max(elapsed_, duration_);
        if (consume) freshSignal_ = false;
        selectState(transition->to, transition->blendSeconds);
        time_ = transition->startSeconds;
        delta -= step;
        publishState = transition->publishState;
    }
    tick(delta);
    // Continuous layers use the full wall step regardless of any base-state boundaries.
    if (graphLayers_.empty()) {
        for (auto& frame : clipLayers_)
            if (restartStates(frame).empty()) frame.time += layerDelta * frame.layer->rate;
    } else {
        for (std::size_t i = 0; i < graphLayers_.size(); ++i) {
            auto& child = graphLayers_[i];
            child.advance(layerDelta, playbackRate);
            graph_.mergeConsumedTriggers(child.graph_);
            refreshLayerFrame(i);
        }
    }
    return publishState;
}
}

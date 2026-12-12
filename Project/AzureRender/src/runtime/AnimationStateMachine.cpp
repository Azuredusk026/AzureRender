#include "runtime/AnimationStateMachine.hpp"
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
namespace azurerender {
namespace {
struct StateMachineClipLayer : AnimationClipLayer {
    std::set<std::string> restartOn;
    std::string timeParameter;
    std::vector<std::string> subtreeRoots;
};

// The machine creates every layer definition. Render frames expose only its sampling data.
const std::set<std::string>& restartStates(const AnimationClipLayerFrame& frame) {
    return static_cast<const StateMachineClipLayer&>(*frame.layer).restartOn;
}
}

AnimationStateMachine AnimationStateMachine::parse(const nlohmann::json& document) {
    const auto version=document.at("schemaVersion");
    if (!version.is_number_integer() || version < 1 || version > 6)
        throw std::invalid_argument("Unsupported animation graph version");
    const bool hasTimeline = version >= 3;
    AnimationStateMachine machine;
    if (document.contains("inertialization")) {
        const auto& settings = document.at("inertialization");
        if (version != 6 || !settings.is_object() || settings.size() != 1 ||
            !settings.contains("schemaVersion") || !settings.at("schemaVersion").is_number_integer() ||
            settings.at("schemaVersion") != 1)
            throw std::invalid_argument("Expected inertialization version 1 on animation graph version six");
        machine.inertia_.enabled = true;
    }
    if (version == 6) machine.graph_.emplace(document);
    else if (document.contains("parameters"))
        throw std::invalid_argument("Typed parameters require animation graph version six");
    if (version == 2 || (hasTimeline && document.contains("locomotion")))
        machine.locomotion_ = locomotionBlendProfileFromJson(document.at("locomotion"));
    else if (document.contains("locomotion")) throw std::invalid_argument("Locomotion requires animation graph version two or later");
    if (!hasTimeline && document.contains("timeline")) throw std::invalid_argument("Timeline requires animation graph version three or later");
    if (version < 4 && (document.contains("signals") || document.contains("branches")))
        throw std::invalid_argument("Signals require animation graph version four or later");
    if (version < 5 && document.contains("clipLayers"))
        throw std::invalid_argument("Clip layers require animation graph version five or later");
    if (version == 5 || document.contains("clipLayers")) {
        const auto& rows = document.at("clipLayers");
        if (!rows.is_array() || rows.empty() || rows.size() > 4)
            throw std::invalid_argument("Expected one to four named clip layers");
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
    for (const auto& state : document.at("states")) {
        if (version < 6 && (state.contains("blendSpace") || state.contains("syncGroup")))
            throw std::invalid_argument("Blend spaces and sync groups require animation graph version six");
        const auto name = state.at("name").get<std::string>();
        const auto clip = state.at("clip");
        if (name.empty() || !clip.is_number_integer() || clip.get<std::int64_t>() < 0 || clip.get<std::uint64_t>() > UINT32_MAX
            || !machine.states_.emplace(name, State{clip.get<std::uint32_t>(), state.value("loop", true)}).second)
            throw std::invalid_argument("Invalid or duplicate animation state");
    }
    for (const auto& frame : machine.clipLayers_)
        for (const auto& state : restartStates(frame))
            if (!machine.states_.count(state))
                throw std::invalid_argument("Unknown animation layer restart state: " + state);
    if (document.contains("eventTracks")) {
        const auto& tracks = document.at("eventTracks");
        if (!tracks.is_array()) throw std::invalid_argument("Animation event tracks must be an array");
        std::set<std::uint32_t> usedClips;
        for (const auto& state : machine.states_) usedClips.insert(state.second.clip);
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
    if (!machine.graph_) {
        for (const auto& transition : document.at("transitions")) {
            Transition value{transition.at("from").get<std::string>(), transition.at("to").get<std::string>(),
                transition.at("parameter").get<std::string>(), transition.at("value").get<bool>(), transition.value("blendSeconds", 0.0)};
            if (!machine.states_.count(value.from) || !machine.states_.count(value.to) || value.parameter.empty()
                || !std::isfinite(value.blendSeconds) || value.blendSeconds < 0 || value.blendSeconds > 10)
                throw std::invalid_argument("Invalid animation transition");
            machine.transitions_.push_back(std::move(value));
        }
    }
    const auto checkedEdge = [&](const nlohmann::json& transition, const std::string& from, double after) {
        TimedTransition next{transition.at("to").get<std::string>(), after,
            transition.value("blendSeconds", 0.0), transition.value("startSeconds", 0.0), false};
        if (!machine.states_.count(from) || !machine.states_.count(next.to) ||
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
            if (next.publishState && (next.afterSeconds == 0 || machine.states_.at(from).loop))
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
            if (name.empty() || machine.states_.count(name) || !machine.signals_.insert(name).second)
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
    return machine;
}

AnimationGraph& AnimationStateMachine::graph() {
    if (!graph_) throw std::invalid_argument("Typed animation inputs require graph version six");
    return *graph_;
}

bool AnimationStateMachine::hasParameter(const std::string& name) const {
    if (graph_) return graph_->hasParameter(name);
    return parameters_.count(name) || std::any_of(transitions_.begin(), transitions_.end(),
        [&](const Transition& edge) { return edge.parameter == name; });
}

void AnimationStateMachine::set(const std::string& name, bool value) {
    if (graph_) graph_->set(name, value);
    else parameters_[name] = value;
}

void AnimationStateMachine::bindSkeleton(const std::vector<std::string>& paths) {
    if (!graph_ || clipLayers_.empty()) return;
    const std::set<std::string> skeleton(paths.begin(), paths.end());
    if (skeleton.size() != paths.size() || skeleton.count(""))
        throw std::invalid_argument("Ambiguous animation skeleton paths");
    auto layers = clipLayers_;
    for (auto& frame : layers) {
        const auto& source = static_cast<const StateMachineClipLayer&>(*frame.layer);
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
    clipLayers_.swap(layers);
}

void AnimationStateMachine::select(const std::string& state, double blendSeconds) {
    if (!std::isfinite(blendSeconds) || blendSeconds < 0 || blendSeconds > 10) throw std::invalid_argument("Invalid crossfade duration");
    if (signals_.count(state)) {
        signal_ = state;
        freshSignal_ = true;
        return;
    }
    if (!states_.count(state)) throw std::invalid_argument("Unknown animation state: " + state);
    signal_.clear();
    freshSignal_ = false;
    selectState(state, blendSeconds);
}
void validateAnimationClipLayerTimes(const nlohmann::json& layerTimes) {
    if (!layerTimes.is_object() || layerTimes.size() > 4)
        throw std::invalid_argument("Expected up to four named clip layer times");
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

void AnimationStateMachine::selectState(const std::string& state, double blendSeconds) {
    if (state_ == state) { pending_.clear(); return; }
    if (graph_) {
        graph_->enter(state, inertia_.enabled ? 0 : blendSeconds);
        if (inertia_.enabled) {
            ++inertia_.generation;
            inertia_.duration = blendSeconds;
            blendSeconds = 0;
        }
    }
    else if (blend()<1 && !previous_.empty()) { pending_=state;pendingDuration_=blendSeconds;return; }
    previous_ = state_;
    previousTime_ = time_;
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
bool AnimationStateMachine::advance(double delta, double playbackRate) {
    if (!std::isfinite(delta) || delta < 0) throw std::invalid_argument("Invalid animation time delta");
    if (!std::isfinite(playbackRate)||playbackRate<0)throw std::invalid_argument("Invalid animation playback rate");
    const double layerDelta = delta;
    if (graph_ && (delta * playbackRate > std::numeric_limits<float>::max() ||
                   time_ + delta * playbackRate > std::numeric_limits<float>::max()))
        throw std::invalid_argument("Animation graph clock is out of range");
    for (const auto& frame : clipLayers_)
        if (frame.time + layerDelta * frame.layer->rate > std::numeric_limits<float>::max())
            throw std::invalid_argument("Animation clip layer clock is out of range");
    bool publishState = false;
    if (graph_) {
        if (const auto edge = graph_->transition(state_)) {
            selectState(edge->to, edge->blendSeconds);
            publishState = true;
        }
    } else {
        for (const auto& transition : transitions_)
            if (transition.from == state_ && parameters_[transition.parameter] == transition.value) {
                selectState(transition.to, transition.blendSeconds);
                break;
            }
    }
    const auto tick = [&](double step) {
        const auto nextTime = time_ + step * playbackRate;
        gatherEvents(time_, nextTime);
        time_ = nextTime;
        previousTime_ += step * playbackRate;
        elapsed_ += step;
        if (graph_) graph_->advance(step * playbackRate, time_, blend());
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
    while (pending_.empty()) {
        const TimedTransition* transition = nullptr;
        double wait = std::numeric_limits<double>::infinity();
        bool consume = false;
        const auto consider = [&](const TimedTransition& next, bool once) {
            const double clipWait = std::max(0.0, next.afterSeconds - time_);
            const double exitWait = clipWait == 0 ? 0 : (playbackRate == 0
                ? std::numeric_limits<double>::infinity() : clipWait / playbackRate);
            const double ready = graph_ ? exitWait : std::max(exitWait, duration_ - elapsed_);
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
        const auto tolerance = transition && transition->publishState ? 1e-9 : 0.0;
        if (!transition || wait > delta + tolerance) break;
        if (++traversed > 2 * states_.size())
            throw std::runtime_error("Animation branch limit exceeded in one frame");
        const auto step = std::min(wait, delta);
        tick(step);
        elapsed_ = std::max(elapsed_, duration_);
        if (consume) freshSignal_ = false;
        selectState(transition->to, transition->blendSeconds);
        time_ = transition->startSeconds;
        delta -= step;
        publishState = transition->publishState;
    }
    tick(delta);
    // Continuous layers use the full wall step regardless of any base-state boundaries.
    for (auto& frame : clipLayers_)
        if (restartStates(frame).empty()) frame.time += layerDelta * frame.layer->rate;
    return publishState;
}
}

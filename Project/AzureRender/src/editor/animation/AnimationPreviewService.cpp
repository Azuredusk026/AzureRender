#include "editor/animation/AnimationPreviewService.hpp"
#include "animation/PresentedPose.hpp"
#include "assets/AssetDeformation.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace azurerender {
namespace {
constexpr double kTimelineSeconds = 600;
constexpr std::size_t kTrackBudget = 32;

double clipDuration(const AssetAnimation& clip) {
    return std::clamp(static_cast<double>(clip.endTime) - clip.startTime, 0., kTimelineSeconds);
}

void requireTimeline(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}

std::vector<AnimationPreviewService::Target> collectTargets(const LoadedAsset& asset) {
    std::vector<AnimationPreviewService::Target> targets;
    std::map<std::uint32_t, const MorphTargetRange*> owners;
    for (const auto& range : asset.morphRanges) {
        requireTimeline(range.node < asset.nodes.size(), "Morph owner is missing");
        const auto [it, first] = owners.emplace(range.node, &range);
        const auto& prototype = *it->second;
        // Several glTF primitives can share a single set of weights on their node.
        requireTimeline(range.targets.size() == prototype.targets.size(), "Inconsistent morph target counts");
        for (std::size_t i = 0; i < range.targets.size(); ++i) {
            const auto& name = range.targets[i].name;
            requireTimeline(prototype.targets[i].name == name, "Inconsistent morph target order");
            if (!first) continue;
            requireTimeline(targets.size() < kMorphTargetBudget, "Morph preview target budget exceeded");
            const bool fallback = range.targets[i].generatedName || name.empty();
            targets.push_back({fallback ? "Target #" + std::to_string(i) : name, range.node, i, 0.F, name});
        }
    }
    return targets;
}

// Keep only what pose evaluation needs. Geometry, materials and morph deltas
// belong to the renderer and never enter the timeline's undo history.
void releaseGeometry(LoadedAsset& asset) {
    std::vector<AssetVertex>().swap(asset.vertices);
    std::vector<std::uint32_t>().swap(asset.indices);
    std::vector<AssetMaterial>().swap(asset.materials);
    std::vector<AssetPrimitive>().swap(asset.primitives);
    std::vector<std::array<float, 2>>().swap(asset.texcoord1);
    std::vector<std::array<float, 4>>().swap(asset.vertexColors);
    for (auto& range : asset.morphRanges) {
        for (auto& target : range.targets) {
            std::vector<std::array<float, 3>>().swap(target.positions);
            std::vector<std::array<float, 3>>().swap(target.normals);
            std::vector<std::array<float, 3>>().swap(target.tangents);
        }
    }
}

AssetPose posed(const LoadedAsset& asset, const NodeAnimationFrame& frame) {
    auto result = samplePresentedAnimationPose(asset, frame);
    if (frame.expression) result = applyExpressionPose(asset, result, *frame.expression, frame.expressionWeight);
    for (auto& weights : result.morphWeights)
        for (std::size_t i = 0; i < std::min(weights.size(), frame.morph.size()); ++i)
            if (frame.morph[i] != 0) weights[i] = frame.morph[i];
    applyMorphOverrides(asset, result, frame.morphOverrides);
    return result;
}
}  // namespace

struct AnimationPreviewService::Binding {
    LoadedAsset asset;
    AnimationStateMachine initial;
    std::vector<Clip> clips;
    std::vector<Target> targets;
    std::string state;
    bool configured = false, animatedMorphs = false;
    std::array<float, 2> morph{};
    std::shared_ptr<const ExpressionPose> expression;
    float expressionWeight = 1;
    std::optional<nlohmann::json> layerTimes;
};

AnimationPreviewService::Track AnimationPreviewService::load(const EditorContext& context, const std::string& node) {
    const auto& nodes = context.scene().nodes;
    const auto selected = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.id == node; });
    requireTimeline(selected != nodes.end() && !selected->resourceId.empty(), "Select a model in the hierarchy");
    const auto resources = context.resourceStatuses();
    const auto resource = std::find_if(resources.begin(), resources.end(), [&](const auto& r) {
        return r.id == selected->resourceId;
    });
    requireTimeline(resource != resources.end() && resource->exists, "The selected model is unavailable");

    auto binding = std::make_shared<Binding>();
    auto& asset = binding->asset;
    asset = loadGltfAsset(resource->path.u8string());
    requireTimeline(asset.nodes.size() <= 4096 && asset.jointNodes.size() <= 1024,
                    "Skeleton exceeds preview node budget");
    releaseGeometry(asset);
    binding->targets = collectTargets(asset);
    for (const auto& clip : asset.animations)
        for (const auto& channel : clip.channels)
            if (channel.path == AssetAnimationPath::Weights) binding->animatedMorphs = true;

    Track track;
    track.binding = binding;
    const auto data = context.componentData(node, "azure.animator");
    binding->configured = !data.is_null() && !data.value("asset", std::string()).empty();
    nlohmann::json graph;
    if (binding->configured) {
        std::ifstream input(context.assets().resolveReference(data.at("asset").get<std::string>()));
        input >> graph;
        binding->state = data.at("state").get<std::string>();
    } else if (!asset.animations.empty()) {
        // Model inspection uses the same state machine without requiring an authored component.
        binding->state = "Clip #0";
        graph = {{"schemaVersion", 1}, {"initial", binding->state},
                 {"transitions", nlohmann::json::array()}, {"states", nlohmann::json::array()}};
        for (std::size_t i = 0; i < asset.animations.size(); ++i)
            graph["states"].push_back({{"name", "Clip #" + std::to_string(i)}, {"clip", i}});
    }
    if (!graph.is_null()) {
        binding->initial = AnimationStateMachine::parse(graph);
        if (!binding->initial.clipLayers().empty()) {
            binding->initial.bindSkeleton(animationSkeletonPaths(asset));
            validateMaskedAnimationLayers(asset, binding->initial.clipLayers());
        }
        for (const auto& row : graph.at("states")) {
            const auto index = row.at("clip").get<std::uint32_t>();
            requireTimeline(index < asset.animations.size(), "Animation clip does not match the model");
            binding->clips.push_back({row.at("name").get<std::string>(), index, row.value("loop", true)});
        }
        track.seek(binding->state, 0, {}, .18);
    }
    if (!data.is_null()) {
        binding->morph = {data.value("morph0", 0.F), data.value("morph1", 0.F)};
        const auto authored = morphOverridesFromJson(data.value("morphOverrides", std::string()));
        if (!authored.empty()) {
            auto pose = bindAnimationPose(asset);
            applyMorphOverrides(asset, pose, authored);
            for (const auto& target : binding->targets) track.morphOverrides.push_back(authored.at(target.slot));
        }
        const auto expression = data.value("expression", std::string());
        if (!expression.empty()) {
            const auto preset = nlohmann::json::parse(expression);
            if (preset.contains("clipLayerTimes")) binding->layerTimes = preset.at("clipLayerTimes");
            if (!binding->layerTimes || preset.size() != 1) {
                binding->expression = std::make_shared<ExpressionPose>(expressionPoseFromJson(preset));
                binding->expressionWeight = data.value("expressionWeight", 1.F);
                static_cast<void>(applyExpressionPose(asset, bindAnimationPose(asset), *binding->expression,
                                                      binding->expressionWeight));
            }
        }
    }
    return track;
}

void AnimationPreviewService::Track::seek(const std::string& state, double time,
                                         const std::string& from, double fade) {
    requireTimeline(!binding->clips.empty(), "The model has no animation clips");
    requireTimeline(std::isfinite(time) && time >= 0 && time <= kTimelineSeconds,
                    "Timeline time must be between 0 and 600 seconds");
    requireTimeline(std::isfinite(fade) && fade >= 0 && fade <= 10,
                    "Crossfade duration must be between 0 and 10 seconds");
    auto candidate = binding->initial;
    if (!from.empty()) candidate.select(from);
    candidate.select(state.empty() ? binding->state : state, from.empty() ? 0 : fade);
    candidate.advance(time);
    // A preview samples poses only. Never accumulate or dispatch gameplay events.
    static_cast<void>(candidate.takeEvents());
    if (candidate.usesGraph()) static_cast<void>(sampleAnimationBlend(binding->asset, candidate.samples()));
    if (!loopConfigured) loop = candidate.loop();
    machine = std::move(candidate);
    crossfade = fade;
    previous = from;
}

double AnimationPreviewService::Track::duration() const {
    if (binding->clips.empty()) return 0;
    return clipDuration(binding->asset.animations.at(machine.clip()));
}

double AnimationPreviewService::Track::position() const {
    const auto end = duration();
    if (loop && end > 0 && machine.time() > end) return std::fmod(machine.time(), end);
    return std::min(machine.time(), end);
}

unsigned AnimationPreviewService::Track::totalFrames(double seconds) const {
    // glTF stores single-precision key times. Recover exact frame boundaries.
    const auto ticks = seconds * fps;
    return static_cast<unsigned>(std::floor(ticks + std::max(1., ticks) * 1e-7));
}

unsigned AnimationPreviewService::Track::currentFrame(double time, double seconds) const {
    return std::min(totalFrames(seconds), static_cast<unsigned>(std::round(std::clamp(time, 0., seconds) * fps)));
}

NodeAnimationFrame AnimationPreviewService::Track::frame(const std::string& node, PreviewPose preview) const {
    NodeAnimationFrame result;
    result.node = node;
    if (!binding->clips.empty()) {
        result.clip = machine.clip();
        result.time = machine.time();
        result.loop = loop && (playing || std::abs(result.time - duration()) > 1e-6);
        result.previousClip = machine.previousClip();
        result.previousTime = machine.previousTime();
        result.previousLoop = machine.previousLoop();
        result.blend = machine.blend();
        result.samples = machine.samples();
        if (result.loop != machine.loop())
            for (auto& sample : result.samples)
                if (sample.clip == result.clip) sample.loop = result.loop;
        result.clipLayers = machine.presentationClipLayers(binding->layerTimes ? &*binding->layerTimes : nullptr);
    }
    result.morph = binding->morph;
    result.expressionWeight = preview ? 1.F : binding->expressionWeight;
    result.expression = preview ? std::move(preview) : binding->expression;
    const auto& targets = binding->targets;
    if (morphOverrides.empty()) return result;
    if (targets.front().owner == targets.back().owner) {
        result.morphOverrides = morphOverrides;
    } else {
        // A flat render override broadcasts to every mesh node. Independent owners
        // instead use the existing immutable sampled pose so each has its own layout.
        auto pose = posed(binding->asset, result);
        for (std::size_t i = 0; i < targets.size(); ++i)
            pose.morphWeights.at(targets[i].owner).at(targets[i].slot) = morphOverrides.at(i);
        result.inertialPose = std::make_shared<const AssetPose>(std::move(pose));
        result.expression.reset();
        result.morph = {};
    }
    return result;
}

std::vector<float> AnimationPreviewService::Track::weights(const NodeAnimationFrame& source) const {
    if (!morphOverrides.empty()) return morphOverrides;
    std::vector<float> values;
    const auto& asset = binding->asset;
    if (binding->targets.empty()) return values;
    const bool sampled = binding->animatedMorphs || source.expression || source.inertialPose ||
                         source.morph != std::array<float, 2>{} || !source.morphOverrides.empty();
    const auto effective = sampled ? posed(asset, source) : AssetPose{};
    const auto& weights = sampled ? effective.morphWeights : asset.defaultMorphWeights;
    for (const auto& target : binding->targets) {
        const float value = weights.at(target.owner).at(target.slot);
        requireTimeline(std::isfinite(value), "Nonfinite morph source weight");
        values.push_back(value);
    }
    return values;
}

void AnimationPreviewService::synchronize(EditorContext& context) {
    const auto version = context.assetBindingVersion();
    if (!fingerprint_.empty() && revision_ == context.revision() && assetVersion_ == version) return;
    const auto fingerprint = context.documentVersion().contentHash;
    if (fingerprint_ != fingerprint || assetVersion_ != version) {
        tracks_.clear();
        poses_.clear();
        cachedNode_.clear();
        cachedFailure_.clear();
        cached_ = {};
    }
    revision_ = context.revision();
    assetVersion_ = version;
    fingerprint_ = fingerprint;
}

const AnimationPreviewService::Track& AnimationPreviewService::lookup(EditorContext& context, const std::string& node) {
    synchronize(context);
    requireTimeline(!node.empty(), "A preview requires a model node");
    if (const auto found = tracks_.find(node); found != tracks_.end()) return found->second;
    if (cachedNode_ != node) {
        cachedNode_ = node;
        cachedFailure_.clear();
        cached_ = {};
        try {
            cached_ = load(context, node);
        } catch (const std::exception& error) {
            cachedFailure_ = error.what();
        }
    }
    if (!cached_.binding) throw std::invalid_argument(cachedFailure_);
    return cached_;
}

AnimationPreviewService::Track& AnimationPreviewService::activate(EditorContext& context, const std::string& node,
                                                                const NodeAnimationFrame* source) {
    const auto& baseline = lookup(context, node);
    if (const auto found = tracks_.find(node); found != tracks_.end()) return found->second;
    requireTimeline(tracks_.size() < kTrackBudget, "Animation timeline capacity is 32 objects");
    auto track = baseline;
    if (source && source->node == node && !track.binding->clips.empty()) {
        const auto& clips = track.binding->clips;
        const auto match = std::find_if(clips.begin(), clips.end(), [&](const auto& c) { return c.index == source->clip; });
        if (match != clips.end()) track.seek(match->name, source->time, {}, .18);
    }
    return tracks_.emplace(node, std::move(track)).first->second;
}

void AnimationPreviewService::prepare(EditorContext& context, const std::string& node, const NodeAnimationFrame* source) {
    activate(context, node, source);
}

AnimationPreviewService::View AnimationPreviewService::inspect(EditorContext& context, const std::string& node,
                                                               const NodeAnimationFrame* source) {
    const auto& track = lookup(context, node);
    View view;
    view.active = tracks_.count(node) != 0;
    view.configured = track.binding->configured;
    view.clips = track.binding->clips;
    view.state = track.machine.state();
    view.previous = track.previous;
    view.duration = track.duration();
    view.time = track.position();
    view.speed = track.speed;
    view.playing = track.playing;
    view.crossfade = track.crossfade;
    view.loop = track.loop;
    view.fps = track.fps;
    const bool external = !view.active && source && source->node == node;
    if (external && std::isfinite(source->time)) {
        const auto clip = std::find_if(view.clips.begin(), view.clips.end(),
                                       [&](const auto& item) { return item.index == source->clip; });
        if (clip != view.clips.end()) {
            view.state = clip->name;
            view.loop = source->loop;
            view.duration = clipDuration(track.binding->asset.animations.at(clip->index));
            view.time = std::clamp(source->time, 0., view.duration);
        }
    }
    view.frame = track.currentFrame(view.time, view.duration);
    view.total = track.totalFrames(view.duration);
    view.targets = track.binding->targets;
    if (!view.targets.empty()) {
        const auto weights = track.morphOverrides.empty() ? track.weights(external ? *source : track.frame(node, previewPose(node)))
                                                          : track.morphOverrides;
        for (std::size_t i = 0; i < view.targets.size(); ++i) view.targets[i].weight = weights[i];
    }
    return view;
}

void AnimationPreviewService::seek(EditorContext& context, const std::string& node, const std::string& state,
                                   double time, const std::string& previous, double crossfade) {
    auto candidate = lookup(context, node);
    requireTimeline(tracks_.count(node) || tracks_.size() < kTrackBudget, "Animation timeline capacity is 32 objects");
    candidate.seek(state, time, previous, crossfade);
    tracks_.insert_or_assign(node, std::move(candidate));
}

nlohmann::json AnimationPreviewService::sample(const EditorContext& context, const std::string& node,
                                              const std::string& state, double time,
                                              const std::string& previous, double crossfade) {
    // Sample authored inputs independently of live playback, overrides and undo history.
    auto candidate = load(context, node);
    candidate.seek(state, time, previous, crossfade);
    static_cast<void>(posed(candidate.binding->asset, candidate.frame(node)));
    return candidate.describe();
}

void AnimationPreviewService::play(EditorContext& context, const std::string& node) {
    requireTimeline(!lookup(context, node).binding->clips.empty(), "The model has no animation clips");
    activate(context, node).playing = true;
}

void AnimationPreviewService::pause(const std::string& node) {
    const auto found = tracks_.find(node);
    requireTimeline(found != tracks_.end(), "No animation timeline for node");
    found->second.playing = false;
}

void AnimationPreviewService::clear(const std::string& node) {
    if (node.empty()) {
        tracks_.clear();
        poses_.clear();
    } else {
        tracks_.erase(node);
        poses_.erase(node);
    }
}

void AnimationPreviewService::advance(EditorContext& context, double delta) {
    requireTimeline(std::isfinite(delta) && delta >= 0, "Preview delta must be finite and nonnegative");
    if (tracks_.empty() && poses_.empty() && cachedNode_.empty()) return;
    synchronize(context);
    for (auto& [node, track] : tracks_) {
        if (!track.playing) continue;
        if (!track.machine.clipLayers().empty()) {
            track.machine.advance(delta, track.speed);
            static_cast<void>(track.machine.takeEvents());
            continue;
        }
        auto step = delta;
        if (!track.loop) step = std::min(step, std::max(0., (track.duration() - track.machine.time()) / track.speed));
        track.machine.advance(step, track.speed);
        static_cast<void>(track.machine.takeEvents());
        if (!track.loop && track.machine.time() >= track.duration() - 1e-6) track.playing = false;
    }
}

void AnimationPreviewService::configure(EditorContext& context, const std::string& node, double speed, bool loop) {
    requireTimeline(std::isfinite(speed) && speed >= .05 && speed <= 4,
                    "Animation preview speed must be between 0.05 and 4");
    requireTimeline(!lookup(context, node).binding->clips.empty(), "The model has no animation clips");
    auto& track = activate(context, node);
    track.speed = speed;
    track.loop = loop;
    track.loopConfigured = true;
}

void AnimationPreviewService::setFps(EditorContext& context, const std::string& node, unsigned fps) {
    requireTimeline(fps == 24 || fps == 30 || fps == 60, "Choose 24, 30 or 60 FPS");
    requireTimeline(!lookup(context, node).binding->clips.empty(), "The model has no animation clips");
    activate(context, node).fps = fps;
}

void AnimationPreviewService::step(EditorContext& context, const std::string& node, int frames) {
    requireTimeline(frames == -1 || frames == 1, "Frame step must be -1 or +1");
    const auto& track = lookup(context, node);
    const int current = static_cast<int>(track.currentFrame(track.position(), track.duration()));
    const int next = std::clamp(current + frames, 0, static_cast<int>(track.totalFrames(track.duration())));
    const auto time = std::min(track.duration(), static_cast<double>(next) / track.fps);
    seek(context, node, track.machine.state(), time, track.previous, track.crossfade);
    pause(node);
}

void AnimationPreviewService::reset(EditorContext& context, const std::string& node) {
    const auto& track = lookup(context, node);
    seek(context, node, track.machine.state(), 0, {}, track.crossfade);
    pause(node);
}

void AnimationPreviewService::setMorph(EditorContext& context, const std::string& node,
                                      std::size_t index, double weight) {
    requireTimeline(std::isfinite(weight) && weight >= 0 && weight <= 1, "Morph weight must be in [0, 1]");
    const auto& binding = *lookup(context, node).binding;
    requireTimeline(index < kMorphTargetBudget && index < binding.targets.size(), "Morph index is out of range");
    auto& track = activate(context, node);
    if (track.morphOverrides.empty()) track.morphOverrides = track.weights(track.frame(node, previewPose(node)));
    track.morphOverrides.at(index) = static_cast<float>(weight);
}

void AnimationPreviewService::resetMorphs(EditorContext& context, const std::string& node) {
    const auto count = lookup(context, node).binding->targets.size();
    requireTimeline(count > 0, "The selected model has no morph targets");
    activate(context, node).morphOverrides.assign(count, 0.F);
}

AnimationPreviewService::PreviewPose AnimationPreviewService::previewPose(const std::string& node) const {
    const auto it = poses_.find(node);
    return it == poses_.end() ? nullptr : it->second;
}

void AnimationPreviewService::setPreviewPose(EditorContext& context, const std::string& node,
                                          PreviewPose pose, const NodeAnimationFrame* source) {
    synchronize(context);
    if (!pose) {
        requireTimeline(poses_.erase(node) != 0, "No expression preview to clear");
        return;
    }
    requireTimeline(poses_.count(node) || poses_.size() < kTrackBudget, "Expression preview capacity is 32 objects");
    const auto& asset = lookup(context, node).binding->asset;
    static_cast<void>(applyExpressionPose(asset, bindAnimationPose(asset), *pose));
    if (!source || source->node != node) activate(context, node);
    poses_.insert_or_assign(node, std::move(pose));
}

nlohmann::json AnimationPreviewService::expression(EditorContext& context, const std::string& node,
                                                   const std::string& name, const NodeAnimationFrame* source) {
    const auto view = inspect(context, node, source);
    requireTimeline(!view.targets.empty(), "The selected model has no morph targets");
    const auto& asset = lookup(context, node).binding->asset;
    const auto paths = animationSkeletonPaths(asset);
    ExpressionPose pose;
    pose.id = name;
    pose.skeletonFingerprint = expressionSkeletonFingerprint(asset);
    for (const auto& target : view.targets)
        pose.morphs.push_back({paths.at(target.owner), target.bindingName, target.weight});
    const auto encoded = expressionPoseToJson(pose);
    // A preset must bind unambiguously to this model before any file is created.
    static_cast<void>(applyExpressionPose(asset, bindAnimationPose(asset), expressionPoseFromJson(encoded)));
    return encoded;
}

AnimationPreviewService::Restore AnimationPreviewService::checkpoint(EditorContext& context, const std::string& node) {
    synchronize(context);
    std::map<std::string, Track> saved;
    if (node.empty()) saved = tracks_;
    else if (const auto found = tracks_.find(node); found != tracks_.end()) saved.insert(*found);
    std::map<std::string, PreviewPose> poses;
    if (node.empty()) poses = poses_;
    else if (auto pose = previewPose(node)) poses.emplace(node, std::move(pose));
    return [node, saved = std::move(saved), poses = std::move(poses), version = assetVersion_, content = fingerprint_](
               AnimationPreviewService& service, EditorContext& current) {
        service.synchronize(current);
        requireTimeline(version == service.assetVersion_ && content == service.fingerprint_,
                        "Preview history no longer matches the model binding");
        if (node.empty()) service.tracks_ = saved;
        else if (saved.empty()) service.tracks_.erase(node);
        else service.tracks_.insert_or_assign(node, saved.at(node));
        if (node.empty()) service.poses_ = poses;
        else if (poses.empty()) service.poses_.erase(node);
        else service.poses_.insert_or_assign(node, poses.at(node));
    };
}

std::vector<ViewportOverlayLine> AnimationPreviewService::skeletonLines(EditorContext& context) {
    synchronize(context);
    const auto scene = context.scene().renderDescription();
    const auto world = scene::resolveNodeWorldTransforms(scene);
    std::vector<ViewportOverlayLine> lines;
    for (const auto& [id, track] : tracks_) {
        const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(), [&](const auto& value) { return value.id == id; });
        if (node == scene.nodes.end()) continue;
        const auto& asset = track.binding->asset;
        const auto pose = posed(asset, track.frame(id, previewPose(id)));
        const auto& transform = world.at(static_cast<std::size_t>(node - scene.nodes.begin()));
        for (const auto joint : asset.jointNodes) {
            const auto parent = asset.nodes.at(joint).parent;
            if (parent < 0) continue;
            const auto position = [&](std::size_t index) {
                const auto& matrix = pose.nodeWorldMatrices.at(index);
                return internal::transformPosition(transform, {matrix[12], matrix[13], matrix[14]});
            };
            requireTimeline(lines.size() < 4096, "Skeleton helper line budget exceeded");
            lines.push_back({position(joint), position(static_cast<std::size_t>(parent)), {1, .75F, .2F, 1}, id});
        }
    }
    return lines;
}

nlohmann::json AnimationPreviewService::Track::describe() const {
    const auto seconds = duration();
    return {{"state", machine.state()}, {"time", machine.time()}, {"playing", playing},
            {"clip", binding->clips.empty() ? 0U : machine.clip()}, {"blend", machine.blend()},
            {"crossfade", crossfade}, {"previous", previous}, {"speed", speed},
            {"loop", loop}, {"joints", binding->asset.jointNodes.size()}, {"fps", fps}, {"duration", seconds},
            {"frame", currentFrame(position(), seconds)}, {"total", totalFrames(seconds)},
            {"morphOverrides", morphOverrides}};
}

nlohmann::json AnimationPreviewService::describe() const {
    auto result = nlohmann::json::object();
    for (const auto& [node, track] : tracks_) result[node] = track.describe();
    return result;
}

std::vector<NodeAnimationFrame> AnimationPreviewService::frames() const {
    std::vector<NodeAnimationFrame> result;
    result.reserve(tracks_.size());
    for (const auto& [node, track] : tracks_) result.push_back(track.frame(node, previewPose(node)));
    return result;
}

}  // namespace azurerender

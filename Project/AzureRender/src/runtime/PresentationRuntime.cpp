#include "runtime/PresentationRuntime.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/FootPlant.hpp"
#include "animation/FootSole.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/RuntimeSpringBones.hpp"
#include "scene/SceneDescription.hpp"
#include <fstream>
namespace azurerender {
struct RuntimeFootPlant {
    struct Leg {
        std::array<std::string, 3> names;
        Vector3 sole;
        std::optional<Vector3> heel;
        std::string toe;
        std::array<std::size_t, 3> joints{};
        std::optional<std::size_t> toeJoint;
        std::vector<std::size_t> soleVertices;
        BoundShoeEdges shoeEdges;
        std::optional<Vector3> tangentOffset;
        std::optional<float> soleAnkleFloor;
        struct SwingSample {
            Vector3 ankle;
            std::array<Vector3,5> patch;
            Vector3 appliedAnkle{};
            std::array<Vector3,2> appliedAxes{};
            bool raisedPath = false;
            bool held = false;
        };
        std::optional<SwingSample> previousSwing;
        struct Landing {
            Vector3 forward;
            float ankleY, offset, timeLeft;
        };
        std::optional<Landing> landing;
        float soleLift = 0;
        std::optional<Vector3> patchOffset;
        std::array<Vector3, 2> patchAxes{};
        struct PlanarContact {
            ecs::Entity body;
            PlanarSoleSupport plane;
        };
        std::optional<PlanarContact> planarContact;
        FootPlantState state;
        std::array<Vector3, 2> axes{};
        foot_plant::Rotation toeRotation{};
        float heightAtContact = 0;
        float timeInContact = 0;
        struct RiserCache {
            std::uint64_t sceneRevision = 0;
            Matrix4 ankleWorld{};
            Vector3 goalPos{};
            std::array<float, 2> morph{};
            std::optional<Vector3> result;
        };
        std::optional<RiserCache> riserCache;
    };
    FootPlantSettings settings;
    std::array<Leg, 2> legs;
    struct ClipContact {
        std::array<std::array<float, 2>, 2> ranges;
        float overreachReleaseSeconds;
    };
    std::map<std::uint32_t, ClipContact> phases;
    float probeDistance = .15F;
    struct Footprint {
        float minimumWeight, bindBand, maximumLift;
        std::optional<SwingSoleSettings> swing;
        float maximumTangentOffset = 0;
    };
    std::optional<Footprint> footprint;
    std::string meshPath;
    std::shared_ptr<const LoadedAsset> mesh;
    std::shared_ptr<const PreparedAssetAnimations> samples;
    std::optional<Vector3> previousRoot;
    bool previouslySupported = false;
    nlohmann::json observation;
    bool failed = false;
};

namespace {
std::shared_ptr<RuntimeFootPlant> readFootPlant(const nlohmann::json& config) {
    if (!config.is_object() || config.at("schemaVersion") != 1)
        throw std::invalid_argument("footPlant.schemaVersion must be one");
    auto result = std::make_shared<RuntimeFootPlant>();
    auto& limits = result->settings;
    limits.acquire = config.value("acquire", limits.acquire);
    limits.release = config.value("release", limits.release);
    limits.releaseSeconds = config.value("releaseSeconds", limits.releaseSeconds);
    limits.maximumCorrection = config.value("maximumCorrection", limits.maximumCorrection);
    result->probeDistance = config.value("probeDistance", result->probeDistance);
    if (config.contains("soleFootprint")) {
        const auto& source = config.at("soleFootprint");
        RuntimeFootPlant::Footprint values{source.at("minimumWeight"),source.at("bindBand"),source.at("maximumLift"),{}};
        values.maximumTangentOffset = source.value("maximumTangentOffset",0.F);
        if (!(values.minimumWeight > .5F && values.minimumWeight <= 1.F &&
              values.bindBand > 0 && values.bindBand <= .20F &&
              values.maximumLift > 0 && values.maximumLift <= .20F &&
              values.maximumTangentOffset >= 0 && values.maximumTangentOffset <= .02F))
            throw std::invalid_argument("Invalid footPlant sole footprint limits");
        if (source.contains("swingClearance")) {
            const auto& swing = source.at("swingClearance");
            SwingSoleSettings swingLimits{swing.at("maximumLift"),swing.at("probeRadius"),swing.at("maximumGrade"),
                                          swing.value("stepAware",false),swing.value("landingTransfer",false)};
            if (!(swingLimits.maximumLift > 0 && swingLimits.maximumLift <= .20F &&
                  swingLimits.probeRadius >= .05F && swingLimits.probeRadius <= .20F &&
                  swingLimits.maximumGrade > 0 && swingLimits.maximumGrade <= .10F &&
                  (!swingLimits.landingTransfer || swingLimits.stepAware)))
                throw std::invalid_argument("Invalid footPlant.soleFootprint.swingClearance limits");
            values.swing = swingLimits;
        }
        result->footprint = values;
    }
    if (!(limits.release >= 0 && limits.acquire > limits.release && limits.acquire <= 1 &&
          limits.releaseSeconds > 0 && limits.releaseSeconds <= .5F &&
          limits.maximumCorrection > 0 && limits.maximumCorrection <= .6F &&
          result->probeDistance > 0 && result->probeDistance <= .4F))
        throw std::invalid_argument("footPlant has invalid phase or distance settings");
    const auto& legs = config.at("legs");
    if (!legs.is_array() || legs.size() != result->legs.size())
        throw std::invalid_argument("footPlant requires two leg bindings");
    std::set<std::string> names;
    for (std::size_t index = 0; index < legs.size(); ++index) {
        const auto& source = legs[index];
        auto& leg = result->legs[index];
        if (!source.at("joints").is_array() || source.at("joints").size() != 3)
            throw std::invalid_argument("footPlant requires thigh, calf, ankle and a local sole point");
        const auto point = [](const nlohmann::json& value) {
            if (!value.is_array() || value.size() != 3)
                throw std::invalid_argument("A footPlant sole point requires three coordinates");
            const auto result = value.get<Vector3>();
            if (!std::all_of(result.begin(), result.end(), [](float x){return std::isfinite(x);}))
                throw std::invalid_argument("A footPlant sole point must be finite");
            return result;
        };
        leg.names = source.at("joints").get<decltype(leg.names)>();
        leg.sole = point(source.at("sole"));
        if (source.contains("heel")) leg.heel = point(source.at("heel"));
        leg.toe = source.value("toe", std::string{});
        for (const auto& name : leg.names)
            if (name.empty() || !names.insert(name).second) throw std::invalid_argument("Duplicate footPlant bone");
        if (!leg.toe.empty() && !names.insert(leg.toe).second)
            throw std::invalid_argument("Duplicate footPlant toe bone");
    }
    const auto& phases = config.at("contacts");
    if (!phases.is_array() || phases.empty() || phases.size() > 8)
        throw std::invalid_argument("footPlant contacts require one to eight clips");
    for (const auto& contact : phases) {
        const auto& clip = contact.at("clip");
        if (!clip.is_number_integer() || clip.get<std::int64_t>() < 0 || clip.get<std::uint64_t>() > UINT32_MAX)
            throw std::invalid_argument("Invalid footPlant contact clip");
        const auto range = [](const nlohmann::json& value) {
            if (!value.is_array() || value.size() != 2) throw std::invalid_argument("A footPlant phase needs two endpoints");
            const auto out = value.get<std::array<float, 2>>();
            if (!(out[0] >= 0 && out[0] < 1 && out[1] >= 0 && out[1] <= 1 && out[0] != out[1]))
                throw std::invalid_argument("Invalid footPlant contact interval");
            return out;
        };
        const float fade = contact.value("overreachReleaseSeconds", 0.F);
        if (!(fade >= 0 && fade <= .5F)) throw std::invalid_argument("Invalid footPlant overreach release duration");
        if (!result->phases.emplace(clip.get<std::uint32_t>(), RuntimeFootPlant::ClipContact{
            {range(contact.at("left")),range(contact.at("right"))}, fade}).second)
            throw std::invalid_argument("Duplicate footPlant clip");
    }
    return result;
}

void bindFootPlant(RuntimeFootPlant& feet) {
    const auto& asset = *feet.mesh;
    const auto find = [&asset](const std::string& name) {
        const auto test = [&name](const auto& node){return node.name == name;};
        const auto i = std::find_if(asset.nodes.begin(), asset.nodes.end(), test);
        if (i == asset.nodes.end() || i->usesMatrix || std::find_if(i+1, asset.nodes.end(), test) != asset.nodes.end())
            throw std::invalid_argument("Missing or ambiguous footPlant TRS bone: " + name);
        return static_cast<std::size_t>(i-asset.nodes.begin());
    };
    const auto bind = feet.footprint ? std::optional{bindAnimationPose(asset)} : std::nullopt;
    for (auto& leg : feet.legs) {
        std::transform(leg.names.begin(), leg.names.end(), leg.joints.begin(), find);
        if (asset.nodes[leg.joints[1]].parent != static_cast<int>(leg.joints[0]) ||
            asset.nodes[leg.joints[2]].parent != static_cast<int>(leg.joints[1]))
            throw std::invalid_argument("footPlant bones must form a direct chain");
        if (!leg.toe.empty()) {
            leg.toeJoint = find(leg.toe);
            if (asset.nodes[*leg.toeJoint].parent != static_cast<int>(leg.joints[2]))
                throw std::invalid_argument("footPlant toe must be a child of the ankle");
        }
        if (feet.footprint) {
            const auto& footprint = *feet.footprint;
            auto bound = bindFootSole(asset,*bind,leg.joints.back(),leg.toeJoint,
                footprint.minimumWeight,footprint.bindBand);
            leg.soleVertices = std::move(bound.sole);
            if (footprint.maximumTangentOffset > 0)
                leg.shoeEdges = bindShoeEdges(asset,std::move(bound.shoe));
            if (leg.soleVertices.size()<4) throw std::invalid_argument("footPlant sole footprint requires four vertices");
        }
    }
    for (const auto& entry : feet.phases)
        if (entry.first >= asset.animations.size()) throw std::invalid_argument("Unknown footPlant clip");
}

template<class ApplyCandidate>
std::optional<Vector3> correctPlantedRiser(const LoadedAsset& asset, AssetPose& pose,
    const internal::Matrix4& model, const std::array<float,2>& morph, const RuntimeFootPlant::Leg& leg,
    const PhysicsWorld& physics, float floorReach, float floorNormalY, float limit, ApplyCandidate applyCandidate) {
    using namespace internal;
    if (leg.shoeEdges.edges.empty()) return {};
    const auto floorAt = [&](const Vector3& point) {
        constexpr float rise = .012F;
        return physics.staticSurfaceCrossing({point[0],point[1]+rise,point[2]}, {0,-floorReach-rise,0},floorNormalY,1.001F);
    };
    const auto patch = soleContactPatch<true>(asset,pose,model,morph,leg.soleVertices);
    std::optional<StaticSurfaceHit> support;
    float referenceGap = std::numeric_limits<float>::infinity();
    float lowestSupport = std::numeric_limits<float>::infinity();
    float highestSupport = -lowestSupport;
    std::size_t referenceCoverage = 0;
    for (const auto& point : patch) {
        if (const auto hit = floorAt(point)) {
            ++referenceCoverage;
            lowestSupport = std::min(lowestSupport,hit->position[1]);
            highestSupport = std::max(highestSupport,hit->position[1]);
            const float gap = point[1]-hit->position[1];
            if (gap<referenceGap) {
                referenceGap=gap;
                support=hit;
            }
        }
    }
    if (!support || referenceGap < -.002F || referenceGap > .01F) return {};
    const auto riser = [&](const Vector3& start, const Vector3& end) {
        const auto displacement = subtract(end,start);
        if (vectorLength(displacement)<1e-6F) return std::optional<StaticSurfaceHit>{};
        return physics.staticSurfaceCrossing(start,displacement,-.3F,.3F,SweepTriangleFaces::Both);
    };
    const auto faceUnderPatch = [&] {
        auto start = support->position;
        start[1] -= .004F;
        for (auto point : patch) {
            point[1] = start[1];
            if (riser(start,point)) return true;
        }
        return false;
    };
    if (!leg.tangentOffset && highestSupport-lowestSupport<.04F && !faceUnderPatch()) return {};
    const auto shoeCrossing = [&](const AssetPose& shape) -> std::optional<StaticSurfaceHit> {
        std::vector<Vector3> vertices;
        vertices.reserve(leg.shoeEdges.vertices.size());
        for (const auto index : leg.shoeEdges.vertices)
            vertices.push_back(transformPosition(model,deformedVertexPosition(asset,index,&shape,morph)));
        return physics.staticSurfaceCrossingEdges(
            vertices, leg.shoeEdges.edges,
            support->position[1] - .04F, support->position[1] + .006F,
            -.3F, .3F, SweepTriangleFaces::Both);
    };
    const auto accept = [&](const Vector3& offset) {
        auto candidate = pose;
        if (!applyCandidate(candidate,offset)) return false;
        const auto adjusted = soleContactPatch<true>(asset,candidate,model,morph,leg.soleVertices);
        float gap = std::numeric_limits<float>::infinity();
        std::size_t coverage = 0;
        bool heldSupport = false;
        for (const auto& point : adjusted) {
            if (const auto hit = floorAt(point)) {
                ++coverage;
                gap = std::min(gap,point[1]-hit->position[1]);
                const auto separation = subtract(hit->position,support->position);
                heldSupport |= hit->entity==support->entity && std::abs(dot(separation,support->normal))<=.006F &&
                    std::abs(point[1]-hit->position[1]-referenceGap)<=.002F;
            }
        }
        if (!heldSupport || coverage<referenceCoverage || std::abs(gap-referenceGap)>.0001F ||
            shoeCrossing(candidate)) return false;
        pose = std::move(candidate);
        return true;
    };
    if (leg.tangentOffset && accept(*leg.tangentOffset)) return leg.tangentOffset;
    if (const auto blocked = shoeCrossing(pose))
        return plantedTangentOffset(blocked->normal,support->normal,limit,accept);
    return {};
}

float contactWeight(const RuntimeFootPlant& feet, const NodeAnimationFrame& frame, std::size_t leg) {
    float confidence = 0;
    for (const auto& sample : frame.samples) {
        const auto found = feet.phases.find(sample.clip);
        if (found == feet.phases.end()) continue;
        const auto& range = found->second.ranges[leg];
        const double phase = std::fmod(sample.time / sample.duration, 1.);
        const bool supports = range[0] < range[1] ? phase >= range[0] && phase < range[1]
                                                 : phase >= range[0] || phase < range[1];
        if (supports) confidence += sample.weight;
    }
    return confidence;
}

foot_plant::Rotation blendRotation(const foot_plant::Rotation& authored, foot_plant::Rotation target, float weight) {
    float dot = 0;
    for (std::size_t axis = 0; axis < target.size(); ++axis) dot += authored[axis] * target[axis];
    float length = 0;
    const float signedWeight = dot < 0 ? -weight : weight;
    for (std::size_t axis = 0; axis < target.size(); ++axis) {
        target[axis] = (1-weight) * authored[axis] + signedWeight * target[axis];
        length += target[axis] * target[axis];
    }
    for (auto& component : target) component /= std::sqrt(length);
    return target;
}
}

namespace {
std::string audioFailureKey(const game::AudioSource& source) {
    return source.asset + std::to_string(source.volume) + std::to_string(source.loop)
        + (source.autoplay ? std::to_string(source.startOffsetSeconds) : std::string{});
}
}

PresentationRuntime::PresentationRuntime(RuntimeLifecycle& runtime,AssetDatabase& assets,bool device):runtime_(runtime),assets_(assets),audio_(device){}
PresentationRuntime::~PresentationRuntime()=default;
const PresentationRuntime::CachedPresentationMesh& PresentationRuntime::loadCachedPresentationMesh(const std::string& path) {
    const auto fsPath = std::filesystem::u8path(path).lexically_normal();
    const std::string key = fsPath.generic_u8string();
    std::error_code ec;
    const auto size = std::filesystem::file_size(fsPath, ec);
    const auto mtime = ec ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(fsPath, ec);
    const std::uint64_t fileSize = ec ? 0 : static_cast<std::uint64_t>(size);
    const std::int64_t mtimeTicks = ec ? 0 : static_cast<std::int64_t>(mtime.time_since_epoch().count());
    const auto found = meshCache_.find(key);
    if (found != meshCache_.end() && found->second.mesh && found->second.animations
        && found->second.fileSize == fileSize && found->second.mtimeTicks == mtimeTicks && !ec) {
        return found->second;
    }
    if (meshCache_.size() >= 8) meshCache_.clear();
    auto mesh = std::make_shared<const LoadedAsset>(loadGltfAsset(path));
    auto prepared = std::make_shared<const PreparedAssetAnimations>(*mesh);
    auto& entry = meshCache_[key];
    entry.fileSize = fileSize;
    entry.mtimeTicks = mtimeTicks;
    entry.mesh = std::move(mesh);
    entry.animations = std::move(prepared);
    return entry;
}

namespace {
Matrix4 resolveSingleNodeWorldTransform(const scene::SceneDescription& scene, std::size_t nodeIndex) {
    std::vector<std::size_t> chain;
    std::size_t current = nodeIndex;
    for (std::size_t depth = 0; depth < scene.nodes.size(); ++depth) {
        chain.push_back(current);
        const auto& parentId = scene.nodes[current].parentId;
        if (parentId.empty()) break;
        const auto parentIt = std::find_if(scene.nodes.begin(), scene.nodes.end(),
            [&](const auto& candidate) { return candidate.id == parentId; });
        if (parentIt == scene.nodes.end()) break;
        const auto parentIdx = static_cast<std::size_t>(parentIt - scene.nodes.begin());
        if (std::find(chain.begin(), chain.end(), parentIdx) != chain.end())
            throw std::runtime_error("Scene transform hierarchy contains a cycle");
        current = parentIdx;
    }
    Matrix4 world = scene::identityMatrix();
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const auto& n = scene.nodes[*it];
        world = internal::multiply(world, scene::composeTrs(n.translation, n.rotation, n.scale));
    }
    return world;
}
}

void PresentationRuntime::synchronize(){
    if(revision_!=runtime_.sceneRevision()){
        for(const auto& sound:sounds_)audio_.release(sound.second.handle);
        sounds_.clear();animations_.clear();failed_.clear();revision_=runtime_.sceneRevision();
    }
    for(auto it=sounds_.begin();it!=sounds_.end();){
        auto* value=runtime_.world().tryGet<game::AudioSource>(it->first);
        auto& sound=it->second;
        if(!value||!value->enabled||runtime_.nodeId(it->first)!=sound.node||
            value->asset!=sound.asset||value->loop!=sound.loop) {
            audio_.release(sound.handle);
            it=sounds_.erase(it);
        }else{
            if(value->volume!=sound.volume) {
                audio_.setVolume(sound.handle,value->volume,value->gainFadeMs);
                sound.volume=value->volume;
            }
            ++it;
        }
    }
    for(auto it=animations_.begin();it!=animations_.end();){auto* value=runtime_.world().tryGet<game::Animator>(it->first);
        if(!value||!value->enabled||value->asset!=it->second.asset||runtime_.nodeId(it->first)!=it->second.node)it=animations_.erase(it);else ++it;}
    auto failure=[this](const std::string& key,const std::exception& error){if(failed_.insert(key).second){errors_.push_back(error.what());RuntimeDiagnostics::instance().warning("presentation",error.what());}};
    runtime_.world().each<game::Animator>([&](auto entity,auto& value){
        const auto key="anim:"+runtime_.nodeId(entity)+value.asset;
        if(!value.enabled||value.asset.empty()||animations_.count(entity)||failed_.count(key))return;
        try{std::ifstream file(assets_.resolveReference(value.asset));nlohmann::json graph;file>>graph;
            auto machine=AnimationStateMachine::parse(graph);machine.select(value.state);
            if (!machine.clipLayers().empty()) {
                const auto scene = runtime_.snapshotScene();
                const auto id = runtime_.nodeId(entity);
                const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                    [&](const auto& candidate) { return candidate.id == id; });
                if (node == scene.nodes.end()) throw std::invalid_argument("Clip layers require a scene node");
                const auto model = std::find_if(scene.resources.begin(), scene.resources.end(),
                    [&](const auto& resource) { return resource.id == node->resourceId; });
                if (model == scene.resources.end()) throw std::invalid_argument("Clip layers require a bound model");
                const auto& cached = loadCachedPresentationMesh(model->path.u8string());
                validateMaskedAnimationLayers(*cached.mesh, machine.clipLayers());
            }
            if(machine.advance(value.startTime))value.state=machine.state();
            if (value.startTime > 0) machine.takeEvents();
            LocomotionBlendState locomotion;
            if(machine.locomotionProfile())evaluateLocomotion(*machine.locomotionProfile(),0,value.startTime,locomotion);
            auto feet = graph.contains("footPlant") ? readFootPlant(graph.at("footPlant")) : nullptr;
            if (feet && !machine.locomotionProfile()) throw std::invalid_argument("footPlant requires a locomotion graph");
            auto springs = graph.contains("springBones") ?
                std::make_shared<RuntimeSpringBones>(graph.at("springBones")) : nullptr;
            animations_.emplace(entity,Animation{value.asset,value.state,runtime_.nodeId(entity),
                std::move(machine),std::move(locomotion),std::move(feet),std::move(springs)});
        }catch(const std::exception& error){failure(key,error);}
    });
    runtime_.world().each<game::AudioSource>([&](auto entity,const auto& value){
        const auto key=audioFailureKey(value);
        if(!value.enabled||value.asset.empty()||sounds_.count(entity)||failed_.count(key))return;
        AudioRuntime::Handle handle = 0;
        try {
            handle = audio_.load(assets_.resolveReference(value.asset), value.loop, value.volume);
            if (value.autoplay) audio_.play(handle, value.startOffsetSeconds);
            sounds_.emplace(entity, Sound{value.asset, runtime_.nodeId(entity), handle, value.volume, value.loop});
            if (value.autoplay) ++starts_;
        } catch (const std::exception& error) {
            if (handle) audio_.release(handle);
            failure(key, error);
        }
    });
}
AudioRuntime::Handle PresentationRuntime::requireAudioSource(ecs::Entity entity) {
    synchronize();
    const auto found = sounds_.find(entity);
    if (found == sounds_.end()) throw std::runtime_error("Entity has no playable audio source");
    return found->second.handle;
}
void PresentationRuntime::play(ecs::Entity entity) {
    // Explicit playback retries the current source; frame synchronization stays bounded.
    const auto* source = runtime_.world().tryGet<game::AudioSource>(entity);
    if (source) failed_.erase(audioFailureKey(*source));
    const auto handle = requireAudioSource(entity);
    audio_.play(handle, source ? source->startOffsetSeconds : 0);
    ++starts_;
}
void PresentationRuntime::stop(ecs::Entity entity) {
    synchronize();
    if (const auto* source=activeAudioSource(entity)) audio_.stop(source->handle);
}
void PresentationRuntime::pause(ecs::Entity entity, bool paused) {
    synchronize();
    if (const auto* source=activeAudioSource(entity)) audio_.setPaused(source->handle, paused);
}
const PresentationRuntime::Sound* PresentationRuntime::activeAudioSource(ecs::Entity entity) const {
    if (revision_ != runtime_.sceneRevision()) return nullptr;
    const auto found = sounds_.find(entity);
    const auto* source = runtime_.world().tryGet<game::AudioSource>(entity);
    if (found == sounds_.end() || !source || !source->enabled ||
        source->asset != found->second.asset || source->loop != found->second.loop ||
        runtime_.nodeId(entity) != found->second.node) return nullptr;
    return &found->second;
}
bool PresentationRuntime::playing(ecs::Entity entity) const {
    const auto* source = activeAudioSource(entity);
    return source && audio_.playing(source->handle);
}
double PresentationRuntime::audioPosition(ecs::Entity entity) const {
    const auto* source = activeAudioSource(entity);
    if (!source) return 0;
    return static_cast<double>(audio_.position(source->handle)) / audio_.description(source->handle).sampleRate;
}
void PresentationRuntime::update(double delta){
    if(!std::isfinite(delta)||delta<0)throw std::invalid_argument("Invalid presentation delta");
    synchronize();audio_.pauseAll(runtime_.state()==RuntimeLifecycle::State::Paused);frames_.clear();
    for(auto& item:animations_){auto& value=*runtime_.world().tryGet<game::Animator>(item.first);auto& animation=item.second;
        try{if(value.state!=animation.state){animation.machine.select(value.state,value.locomotion?value.crossfade:0);animation.state=value.state;}
            if(animation.machine.advance(delta,value.playbackRate))value.state=animation.state=animation.machine.state();
            frames_.push_back({animation.node,animation.machine.clip(),animation.machine.time(),animation.machine.loop(),
                animation.machine.previousClip(),animation.machine.previousTime(),animation.machine.blend(),animation.machine.previousLoop(),{value.morph0,value.morph1}});
            auto& frame=frames_.back();frame.morphOverrides=morphOverridesFromJson(value.morphOverrides);
            std::optional<nlohmann::json> expression;
            const nlohmann::json* layerTimes = nullptr;
            if (!value.expression.empty()) {
                expression.emplace(nlohmann::json::parse(value.expression));
                if (const auto found = expression->find("clipLayerTimes"); found != expression->end())
                    layerTimes = &*found;
            }
            if (!animation.machine.clipLayers().empty())
                frame.clipLayers = animation.machine.presentationClipLayers(layerTimes);
            if(value.locomotion&&animation.machine.locomotionProfile()){
                frame.samples=evaluateLocomotion(*animation.machine.locomotionProfile(),value.locomotionSpeed,
                    delta,animation.locomotion).samples;
                const auto dominant=std::max_element(frame.samples.begin(),frame.samples.end(),
                    [](const auto& a,const auto& b){return a.weight<b.weight;});
                frame.clip=dominant->clip;frame.time=dominant->time;frame.loop=true;frame.blend=1;
            }else animation.locomotion={};
            if (expression && (!layerTimes || expression->size() != 1))
                frame.expression = std::make_shared<ExpressionPose>(expressionPoseFromJson(*expression));
            frame.expressionWeight=value.expressionWeight;
        }catch(const std::exception& error){const auto key=animation.node+value.state;if(failed_.insert(key).second)errors_.push_back(error.what());}
    }
    if(!audio_.hasDevice()&&delta>0){const auto samples=audio_.mix(static_cast<std::uint32_t>(std::min(delta,0.25)*48000));for(float sample:samples)energy_+=sample*sample;}
}
nlohmann::json PresentationRuntime::takeAnimationEvents(ecs::Entity entity) {
    if (revision_ != runtime_.sceneRevision()) return nlohmann::json::array();
    const auto found = animations_.find(entity);
    if (found == animations_.end()) return nlohmann::json::array();
    return found->second.machine.takeEvents();
}
std::string PresentationRuntime::uiDocument(){std::string result;runtime_.world().each<game::GameUiDocument>([&](auto,const auto& value){if(value.enabled&&result.empty())result=value.asset;});return result;}

nlohmann::json PresentationRuntime::footPlantObservation(const std::string& node) const {
    for (const auto& [entity, animation] : animations_)
        if (animation.feet && animation.node == node) return animation.feet->observation;
    return {};
}

nlohmann::json PresentationRuntime::springBoneObservation(const std::string& node) const {
    for (const auto& [entity, animation] : animations_)
        if (animation.springs && animation.node == node) return animation.springs->observation();
    return {};
}

void PresentationRuntime::updateCharacterPose(const scene::SceneDescription& scene, const PhysicsWorld& physics,
    double delta, bool observe) {
    std::map<ecs::Entity, std::pair<std::string, AssetPose>> computedFootPoses;
    for (auto& [entity, animation] : animations_) {
        if (!animation.feet || animation.feet->failed) continue;
        auto& feet = *animation.feet;
        feet.observation = {};
        const auto frame = std::find_if(frames_.begin(), frames_.end(),
            [&](const auto& value){return value.node == animation.node;});
        if (frame == frames_.end() || frame->samples.empty()) {
            for (auto& leg : feet.legs) {
                leg.state = {};
                leg.previousSwing.reset();
                leg.tangentOffset.reset();
            }
            continue;
        }
        try {
            const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                [&](const auto& value){return value.id == animation.node;});
            if (node == scene.nodes.end()) continue;
            const auto resource = std::find_if(scene.resources.begin(), scene.resources.end(),
                [&](const auto& value){return value.id == node->resourceId;});
            if (resource == scene.resources.end()) throw std::invalid_argument("footPlant requires a mesh on the animated node");
            if (feet.meshPath != resource->path) {
                feet.meshPath = resource->path;
                feet.mesh.reset();
                feet.samples.reset();
                feet.previousRoot.reset();
                feet.previouslySupported = false;
                for (auto& leg : feet.legs) {
                    leg.state = {};
                    leg.previousSwing.reset();
                    leg.landing.reset();
                    leg.tangentOffset.reset();
                }
                for (const auto& other : animations_) {
                    const auto& source = other.second.feet;
                    if (source && source.get() != &feet && source->meshPath == feet.meshPath && source->mesh && !source->failed) {
                        feet.mesh = source->mesh;
                        feet.samples = source->samples;
                        break;
                    }
                }
                if (!feet.mesh) {
                    const auto& cached = loadCachedPresentationMesh(feet.meshPath);
                    feet.mesh = cached.mesh;
                    feet.samples = cached.animations;
                }
                bindFootPlant(feet);
            }
            const Matrix4 model = resolveSingleNodeWorldTransform(scene, static_cast<std::size_t>(node - scene.nodes.begin()));
            const auto root = foot_plant::origin(model);
            if (feet.previousRoot && internal::vectorLength(internal::subtract(root,*feet.previousRoot)) > .40F) {
                feet.previouslySupported = false;
                for (auto& leg : feet.legs) {
                    leg.state = {};
                    leg.previousSwing.reset();
                    leg.landing.reset();
                    leg.tangentOffset.reset();
                }
            }
            feet.previousRoot = root;
            const auto* character = runtime_.world().tryGet<game::Character>(entity);
            const auto* transform = runtime_.world().tryGet<ecs::TransformComponent>(entity);
            const bool grounded = character && transform && physics.grounded(entity);
            const bool supported = grounded &&
                internal::vectorLength(physics.groundVelocity(entity)) < .02F;
            const float capsuleBase = character && transform ? transform->translation[1] +
                character->centerOffset - character->radius - character->halfHeight : 0.F;
            std::optional<float> landingFloor;
            Vector3 landingForward{};
            const auto* terrainSwing = feet.footprint && feet.footprint->swing ? &*feet.footprint->swing : nullptr;
            if (terrainSwing && terrainSwing->landingTransfer && transform && feet.previouslySupported && !grounded &&
                delta > 0 && delta <= .035) {
                const auto motion = physics.actualVelocity(entity);
                const float speed = std::hypot(motion[0],motion[2]);
                if (motion[1]<-.25F && speed>.3F) {
                    const float reach = std::min(.06F,std::max(.03F,-motion[1]*static_cast<float>(delta)));
                    const float normalY = 1.F/std::sqrt(1.F+terrainSwing->maximumGrade*terrainSwing->maximumGrade);
                    landingFloor = physics.staticFloorHeight(
                        {transform->translation[0],capsuleBase-reach,transform->translation[2]},capsuleBase,normalY);
                    landingForward = {motion[0]/speed,0,motion[2]/speed};
                }
            }
            feet.previouslySupported = supported;
            const auto idle = animation.machine.locomotionProfile()->samples.front().clip;
            const auto* animator = runtime_.world().tryGet<game::Animator>(entity);
            const bool settled = animator->locomotionSpeed < .05F && std::any_of(frame->samples.begin(),
                frame->samples.end(), [idle](const auto& sample){return sample.clip == idle && sample.weight > .85F;});
            auto settings = feet.settings;
            settings.overreachReleaseSeconds = settings.releaseSeconds;
            for (const auto& sample : frame->samples) {
                const auto found = feet.phases.find(sample.clip);
                if (found != feet.phases.end())
                    settings.overreachReleaseSeconds += sample.weight *
                        std::max(0.F, found->second.overreachReleaseSeconds - settings.releaseSeconds);
            }
            const auto surfaceHit = [&](const Vector3& point) -> std::optional<std::pair<float,ecs::Entity>> {
                const float extent = feet.probeDistance;
                const Vector3 start{point[0],point[1]+extent,point[2]};
                constexpr float radius = .005F;
                if (const auto hit = physics.sphereSweep(start,{0,-2*extent,0},radius,entity)) {
                    const auto* ground = runtime_.world().tryGet<game::RigidBody>(hit->entity);
                    const float floor = start[1] - 2*extent*hit->fraction - radius;
                    if (ground && !ground->trigger && !ground->dynamic && !ground->kinematic)
                        return std::pair{floor,hit->entity};
                }
                return {};
            };
            const auto nearbySurface = [&](const Vector3& point) -> std::optional<std::pair<float,ecs::Entity>> {
                if (const auto hit = surfaceHit(point); hit && std::abs(hit->first-capsuleBase)<.09F) return hit;
                return {};
            };
            const auto surfaceHeight = [&](const Vector3& point) -> std::optional<float> {
                if (const auto hit = nearbySurface(point)) return hit->first;
                return {};
            };
            const auto& asset = *feet.mesh;
            auto pose = samplePresentedAnimationPose(asset,*frame,feet.samples.get());
            if (frame->expression) pose = applyExpressionPose(asset,pose,*frame->expression,frame->expressionWeight);
            auto layer = std::make_shared<RuntimeBoneLayer>();
            layer->authored = frame->expression;
            layer->authoredWeight = frame->expressionWeight;
            auto& diagnostics = feet.observation;
            if (observe) {
                diagnostics["model"] = model;
                diagnostics["feet"] = nlohmann::json::array();
                diagnostics["bones"] = nlohmann::json::array();
            }
            for (std::size_t index = 0; index < feet.legs.size(); ++index) {
                auto& leg = feet.legs[index];
                const auto ankle = leg.joints.back();
                const auto world = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
                const auto animated = foot_plant::origin(world);
                const auto sole = internal::transformPosition(world,leg.sole);
                const float confidence = contactWeight(feet,*frame,index);
                const bool wasPlanted = leg.state.planted;
                std::optional<Vector3> floorTarget;
                std::optional<float> ankleFloor;
                if (supported && !wasPlanted && (!leg.state.requireSwing || settled) &&
                    leg.state.weight == 0 && confidence >= feet.settings.acquire) {
                    if (const auto floor = surfaceHeight(sole)) {
                        float lift = *floor - sole[1];
                        if (leg.heel) {
                            const auto heel = internal::transformPosition(world,*leg.heel);
                            if (const auto heelFloor = surfaceHeight(heel)) lift = std::max(lift,*heelFloor-heel[1]);
                        }
                        floorTarget = animated;
                        (*floorTarget)[1] += std::clamp(lift,-.07F,.07F);
                        if (feet.footprint) {
                            const auto lowest = lowestFootSole(asset,pose,model,frame->morph,leg.soleVertices);
                            if (const auto below = surfaceHeight(lowest.position)) {
                                if (std::abs(*below-*floor)<.006F)
                                    ankleFloor = animated[1]+*below-lowest.position[1]+.0005F;
                            }
                        }
                    }
                }
                const float contactStep = static_cast<float>(delta);
                const auto contactHeight = [&](float y) {
                    return footContactHeight(leg.heightAtContact,y,leg.timeInContact+contactStep,leg.heel.has_value());
                };
                const auto soleLiftAt = [&](float y) {
                    return leg.soleAnkleFloor
                        ? supportSoleLift(*leg.soleAnkleFloor,y,feet.footprint->maximumLift)
                        : 0.F;
                };
                bool anchorInReach = true;
                std::optional<Vector3> resolvedAnchor;
                if (wasPlanted && supported) {
                    auto locked = leg.state.anchor;
                    locked[1] = contactHeight(locked[1]);
                    locked[1] += soleLiftAt(locked[1]);
                    if (leg.patchOffset) {
                        locked = internal::addVectors(locked,*leg.patchOffset);
                        resolvedAnchor = locked;
                    }
                    if (confidence >= settings.release)
                        anchorInReach = foot_plant::canReachAnchor(pose,leg.joints,model,locked);
                }
                auto target = advanceFootPlant(leg.state,animated,floorTarget,confidence,supported,delta,settings,
                                               settled,anchorInReach,resolvedAnchor);
                bool corrected = false;
                float supportGeometryLift = 0;
                float swingLift = 0;
                float swingLead = 0;
                bool landingPrepared = false;
                float landingOffset = 0;
                bool landingRecovery = false;
                bool swingStepBlocked = false;
                SwingStepBlock swingStepBlock = SwingStepBlock::None;
                bool swingStepDetour = false;
                bool swingStepHeld = false;
                float swingStepForecast = 0;
                std::optional<float> swingStepRetainedTread;
                if (leg.state.planted && !wasPlanted) {
                    leg.axes = {internal::normalize(foot_plant::basis(world,0)),
                                internal::normalize(foot_plant::basis(world,1))};
                    if (leg.toeJoint) leg.toeRotation = pose.local[*leg.toeJoint].rotation;
                    leg.heightAtContact = animated[1];
                    leg.timeInContact = 0;
                    leg.soleAnkleFloor = ankleFloor;
                    leg.soleLift = 0;
                    leg.patchOffset.reset();
                    leg.tangentOffset.reset();
                }
                if (!target || !leg.state.planted) leg.planarContact.reset();
                if (!target || !leg.state.planted || leg.planarContact || target->weight<.999F) {
                    leg.tangentOffset.reset();
                    leg.riserCache.reset();
                }
                if (!target) leg.patchOffset.reset();
                if (target) {
                    const bool releasingPatch = !leg.state.planted && leg.patchOffset.has_value();
                    if (!releasingPatch) {
                        target->position[1] = contactHeight(target->position[1]);
                        if (leg.state.planted) leg.soleLift = soleLiftAt(target->position[1]);
                        target->position[1] += leg.soleLift;
                    } else {
                        supportGeometryLift = (*leg.patchOffset)[1];
                    }
                    leg.timeInContact += contactStep;
                    const auto apply = [&](AssetPose& candidate, const FootPlantTarget& goal, const auto& axes) {
                        if (!foot_plant::constrainLeg(asset,candidate,leg.joints,model,goal,axes)) return false;
                        if (leg.toeJoint) {
                            auto& rotation = candidate.local[*leg.toeJoint].rotation;
                            rotation = blendRotation(rotation,leg.toeRotation,goal.weight);
                            resolveAssetPose(asset,candidate);
                        }
                        return true;
                    };
                    bool heldPlane = false;
                    if (leg.planarContact && resolvedAnchor && anchorInReach) {
                        const auto& contact = *leg.planarContact;
                        const auto previousSurface = [&](const Vector3& point) -> std::optional<float> {
                            if (const auto hit = surfaceHit(point); hit && hit->second==contact.body) return hit->first;
                            return {};
                        };
                        auto candidate = pose;
                        if (apply(candidate,{*resolvedAnchor,target->weight},leg.patchAxes)) {
                            const auto patch = soleContactPatch<true>(asset,candidate,model,frame->morph,leg.soleVertices);
                            heldPlane = confirmPlanarSoleSupport(patch,previousSurface,
                                [&](const Vector3& point) { return contact.plane.heightAt(point); });
                            if (heldPlane) {
                                pose = std::move(candidate);
                                supportGeometryLift = (*leg.patchOffset)[1];
                            }
                        }
                    }
                    corrected = heldPlane || apply(pose,*target,releasingPatch ? leg.patchAxes : leg.axes);
                    if (!heldPlane) leg.planarContact.reset();
                    if (!heldPlane && corrected && leg.state.planted && feet.footprint) {
                        leg.patchOffset.reset();
                        const auto patch = soleContactPatch<true>(asset,pose,model,frame->morph,leg.soleVertices);
                        const float remaining = std::max(0.F,feet.footprint->maximumLift-leg.soleLift);
                        const float depth = solePatchDepth(patch,surfaceHeight);
                        const float lift = std::min(depth,remaining);
                        auto adjusted = *target;
                        auto axes = leg.axes;
                        bool aligned = false;
                        if (depth > remaining && character) {
                            std::array<float,std::tuple_size_v<decltype(patch)>> heights{};
                            const auto support = nearbySurface(patch.front());
                            const auto sameSurface = [&](const Vector3& point) -> std::optional<float> {
                                if (const auto hit = nearbySurface(point); support && hit && hit->second==support->second)
                                    return hit->first;
                                return {};
                            };
                            const bool wholePatch = std::all_of(patch.begin(),patch.end(),[&](const Vector3& point) {
                                const auto height = sameSurface(point);
                                if (!height) return false;
                                heights[&point-patch.data()] = *height;
                                return true;
                            });
                            if (wholePatch) {
                                const float normalY = std::cos(character->maximumSlope*.01745329252F);
                                if (const auto surface = fitPlanarSoleSupport(patch,heights,normalY)) {
                                    adjusted.position = surface->apply(target->position);
                                    const auto offset = internal::subtract(adjusted.position,target->position);
                                    if (offset[1] >= 0 && offset[1] <= remaining &&
                                        internal::vectorLength(internal::subtract(adjusted.position,animated)) <= settings.maximumCorrection &&
                                        foot_plant::canReachAnchor(pose,leg.joints,model,adjusted.position)) {
                                        for (auto& axis : axes) axis = foot_plant::rotate(surface->rotation,axis);
                                        auto candidate = pose;
                                        if (apply(candidate,adjusted,axes)) {
                                            const auto trial = soleContactPatch<true>(asset,candidate,model,frame->morph,leg.soleVertices);
                                            float minimumGap = std::numeric_limits<float>::infinity();
                                            aligned = std::all_of(trial.begin(),trial.end(),[&](const Vector3& point) {
                                                const auto height = sameSurface(point);
                                                if (!height) return false;
                                                minimumGap = std::min(minimumGap,point[1]-*height);
                                                return true;
                                            }) && minimumGap >= -.002F && minimumGap <= .01F;
                                            if (aligned) {
                                                pose = std::move(candidate);
                                                leg.planarContact = RuntimeFootPlant::Leg::PlanarContact{support->second,*surface};
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        if (!aligned && lift > 0) {
                            adjusted = *target;
                            adjusted.position[1] += lift;
                            axes = leg.axes;
                            aligned = foot_plant::constrainLeg(asset,pose,leg.joints,model,adjusted,axes);
                        }
                        const float tangentLimit = feet.footprint->maximumTangentOffset;
                        if (character && tangentLimit>0 && target->weight>=.999F && !leg.planarContact) {
                            const auto goal = aligned ? adjusted : *target;
                            const float floorNormalY = std::cos(character->maximumSlope*.01745329252F);
                            const auto applyRiserCandidate = [&](AssetPose& candidate, const Vector3& offset) {
                                auto shifted = goal;
                                shifted.position = internal::addVectors(shifted.position,offset);
                                return internal::vectorLength(internal::subtract(shifted.position,animated)) <= settings.maximumCorrection &&
                                    foot_plant::canReachAnchor(candidate,leg.joints,model,shifted.position) &&
                                    apply(candidate,shifted,axes);
                            };
                            const Matrix4 curAnkleWorld = internal::multiply(model, pose.nodeWorldMatrices[ankle]);
                            const auto nearMat = [](const Matrix4& a, const Matrix4& b) {
                                for (std::size_t k = 0; k < 16; ++k) if (std::abs(a[k] - b[k]) > 1e-4F) return false;
                                return true;
                            };
                            const auto nearVec = [](const Vector3& a, const Vector3& b) {
                                return std::abs(a[0]-b[0])<=1e-4F && std::abs(a[1]-b[1])<=1e-4F && std::abs(a[2]-b[2])<=1e-4F;
                            };
                            if (leg.riserCache && leg.riserCache->sceneRevision == runtime_.sceneRevision()
                                && leg.riserCache->morph == frame->morph
                                && nearVec(leg.riserCache->goalPos, goal.position)
                                && nearMat(leg.riserCache->ankleWorld, curAnkleWorld)) {
                                leg.tangentOffset = leg.riserCache->result;
                                if (leg.tangentOffset) applyRiserCandidate(pose, *leg.tangentOffset);
                            } else {
                                leg.tangentOffset = correctPlantedRiser(asset,pose,model,frame->morph,leg,physics,
                                    std::max(.09F,character->stepHeight),floorNormalY,tangentLimit,applyRiserCandidate);
                                leg.riserCache = RuntimeFootPlant::Leg::RiserCache{
                                    runtime_.sceneRevision(), curAnkleWorld, goal.position, frame->morph, leg.tangentOffset};
                            }
                            if (leg.tangentOffset) {
                                adjusted = goal;
                                adjusted.position = internal::addVectors(adjusted.position,*leg.tangentOffset);
                                aligned = true;
                            }
                        }
                        if (aligned) {
                            leg.patchOffset = internal::subtract(adjusted.position,target->position);
                            leg.patchAxes = axes;
                            supportGeometryLift = (*leg.patchOffset)[1];
                        }
                    }
                }
                if ((supported || landingFloor) && !leg.state.planted && terrainSwing) {
                    const auto& swing = *terrainSwing;
                    float lift = 0;
                    Vector3 extraOffset{};
                    std::optional<RuntimeFootPlant::Leg::SwingSample> swingSample;
                    if (swing.stepAware) {
                        const auto patch = soleContactPatch(asset,pose,model,frame->morph,leg.soleVertices);
                        const float ceiling = capsuleBase+std::max(.09F,character->stepHeight);
                        const float normalY = 1.F/std::sqrt(1.F+swing.maximumGrade*swing.maximumGrade);
                        const auto groundBelow = [&](const Vector3& p) {
                            return physics.staticFloorHeight(p,ceiling,normalY);
                        };
                        const auto freeAnkle = foot_plant::origin(internal::multiply(model,pose.nodeWorldMatrices[ankle]));
                        if (landingFloor) {
                            lift = swingPatchLift(patch,swing,[&](const Vector3& point) -> std::optional<float> {
                                const auto surface = groundBelow(point);
                                return surface && *surface > *landingFloor+.04F ? surface : std::nullopt;
                            });
                            if (lift > 0) {
                                leg.landing = RuntimeFootPlant::Leg::Landing{landingForward,freeAnkle[1],0,.085F};
                                landingPrepared = true;
                            }
                        } else {
                            lift = swingPatchLift(patch,swing,groundBelow);
                        }
                        if (supported && leg.landing) {
                            auto& landing = *leg.landing;
                            landing.timeLeft -= static_cast<float>(delta);
                            if (landing.timeLeft > 0) {
                                const float elapsed = static_cast<float>(delta);
                                const float release = landing.ankleY-freeAnkle[1]-3.6F*elapsed;
                                const auto correction = swingLandingCorrection(patch,landing.forward,landing.offset,
                                    release,elapsed,swing,groundBelow);
                                const auto shift = internal::scaleVector(landing.forward,correction.forward);
                                auto raised = freeAnkle;
                                raised[1] += correction.lift;
                                if (correction.forward == 0 || !physics.sphereSweep(raised,shift,.015F,entity)) {
                                    landing.offset = correction.forward;
                                    lift = correction.lift;
                                    extraOffset = shift;
                                    landingRecovery = true;
                                    landingOffset = correction.forward;
                                }
                            } else {
                                leg.landing.reset();
                            }
                        }
                        if (supported && !landingRecovery && lift == 0 && leg.previousSwing) {
                            swingLead = swingStepLead(patch,internal::subtract(freeAnkle,leg.previousSwing->ankle),
                                swing,groundBelow);
                            lift = swingLead;
                        }
                        if (supported) swingSample = RuntimeFootPlant::Leg::SwingSample{freeAnkle,patch};
                        const bool wasHeld = leg.previousSwing && leg.previousSwing->held;
                        if (grounded && !landingRecovery && (lift > 0 || wasHeld)) {
                            const auto& position = transform->translation;
                            const Vector3 belowCapsule{position[0],capsuleBase-std::max(.09F,character->stepHeight),position[2]};
                            const auto tread = physics.staticFloorHeight(belowCapsule,capsuleBase+.015F,normalY);
                            if (tread) {
                                const float treadLift = swingPatchLift(patch,swing,[&](const Vector3& point) {
                                    const float distance = std::hypot(point[0]-position[0],point[2]-position[2]);
                                    const float treadCeiling = *tread+.006F+distance*swing.maximumGrade;
                                    return physics.staticFloorHeight(point,std::min(ceiling,treadCeiling),normalY);
                                });
                                const auto* previous = leg.previousSwing ? &leg.previousSwing->patch : nullptr;
                                const auto blocked = [&](const Vector3& from, const Vector3& move, float radius) {
                                    return physics.sphereSweep(from,move,radius,entity,SweepTriangleFaces::Both).has_value();
                                };
                                const float clearedLift = swingStepSweepLift(patch,previous,lift,treadLift,blocked,&swingStepBlock);
                                swingStepBlocked = clearedLift < lift;
                                lift = clearedLift;
                                swingLead = std::min(swingLead,lift);
                                if ((swingStepBlocked || wasHeld) && previous) {
                                    const auto regions = soleContactPatch<true>(asset,pose,model,frame->morph,leg.soleVertices);
                                    const float depth = solePatchDepth(regions,groundBelow);
                                    swingStepForecast = swingStepForecastDepth(regions,
                                        internal::subtract(freeAnkle,leg.previousSwing->ankle),swing,groundBelow);
                                    const float required = std::max(depth,swingStepForecast);
                                    constexpr float poseMargin = .002F;
                                    const auto ankleWorld = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
                                    const std::array<Vector3,2> axes{
                                        internal::normalize(foot_plant::basis(ankleWorld,0)),
                                        internal::normalize(foot_plant::basis(ankleWorld,1))};
                                    const auto tryPose = [&](const Vector3& goal,const std::array<Vector3,2>& basis,
                                                             const auto& floor,bool lowerPath) {
                                        if (!foot_plant::canReachAnchor(pose,leg.joints,model,goal)) return false;
                                        auto candidate = pose;
                                        if (!foot_plant::constrainLeg(asset,candidate,leg.joints,model,{goal,1},basis) ||
                                            solePatchDepth(soleContactPatch<true>(asset,candidate,model,frame->morph,leg.soleVertices),
                                                           floor) > .0001F) return false;
                                        const auto end = soleContactPatch(asset,candidate,model,frame->morph,leg.soleVertices);
                                        const bool clear = lowerPath ? swingStepTreadPathClear(*previous,end,blocked) :
                                            swingStepRaisedPathClear(*previous,end,swing.maximumLift,blocked);
                                        if (!clear) return false;
                                        pose = std::move(candidate);
                                        lift = std::max(0.F,goal[1]-freeAnkle[1]);
                                        swingStepDetour = true;
                                        return true;
                                    };
                                    const auto tryLift = [&](float needed,const auto& floor,bool lowerPath) {
                                        const float lastTrial = std::min(swing.maximumLift,needed+.012F);
                                        for (float trial=needed+poseMargin; trial<=lastTrial; trial+=.0025F) {
                                            auto goal=freeAnkle;
                                            goal[1] += trial;
                                            if (tryPose(goal,axes,floor,lowerPath)) return true;
                                        }
                                        return false;
                                    };
                                    if (required > treadLift+poseMargin) tryLift(required,groundBelow,false);
                                    if (!swingStepDetour && leg.previousSwing->raisedPath &&
                                        (wasHeld || required+poseMargin>swing.maximumLift)) {
                                        swingStepRetainedTread = swingStepPriorTread(*previous,swing.maximumLift,
                                            [&](const Vector3& sample,float top) {
                                                return physics.staticFloorHeight(sample,std::min(top,ceiling),normalY);
                                            });
                                    }
                                    const auto endpointFloor = [&](const Vector3& point) {
                                        if (!swingStepRetainedTread) return groundBelow(point);
                                        const auto& ankle=leg.previousSwing->ankle;
                                        const float distance=std::hypot(point[0]-ankle[0],point[2]-ankle[2]);
                                        const float top=*swingStepRetainedTread+.006F+distance*swing.maximumGrade;
                                        return physics.staticFloorHeight(point,std::min(top,ceiling),normalY);
                                    };
                                    if (swingStepRetainedTread && !tryLift(solePatchDepth(regions,endpointFloor),endpointFloor,true)) {
                                        const auto& last = *leg.previousSwing;
                                        auto advance = internal::subtract(freeAnkle,last.appliedAnkle);
                                        advance[1] = 0;
                                        for (const float fraction : {.75F,.5F,.25F,0.F}) {
                                            const auto goal = internal::addVectors(last.appliedAnkle,internal::scaleVector(advance,fraction));
                                            if (internal::vectorLength(internal::subtract(goal,freeAnkle)) > settings.maximumCorrection ||
                                                !tryPose(goal,last.appliedAxes,endpointFloor,true)) continue;
                                            swingStepHeld = true;
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    } else {
                        const auto lowest = lowestFootSole(asset,pose,model,frame->morph,leg.soleVertices);
                        if (lowest.position[1] < capsuleBase+.09F)
                            lift = swingSoleLift(lowest.position,swing,surfaceHeight);
                    }
                    if (lift > 0 || landingOffset > 0 || swingStepDetour) {
                        const auto freeAnkle = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
                        const std::array<Vector3,2> axes{internal::normalize(foot_plant::basis(freeAnkle,0)),
                                                        internal::normalize(foot_plant::basis(freeAnkle,1))};
                        auto lifted = internal::addVectors(foot_plant::origin(freeAnkle),extraOffset);
                        lifted[1] += lift;
                        if (swingStepDetour || foot_plant::constrainLeg(asset,pose,leg.joints,model,{lifted,1},axes)) {
                            swingLift = lift;
                            corrected = true;
                            if (leg.landing)
                                leg.landing->ankleY = foot_plant::origin(internal::multiply(model,pose.nodeWorldMatrices[ankle]))[1];
                            if (swingSample) {
                                swingSample->patch = soleContactPatch(asset,pose,model,frame->morph,leg.soleVertices);
                                const auto applied = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
                                swingSample->appliedAnkle = foot_plant::origin(applied);
                                swingSample->appliedAxes = {internal::normalize(foot_plant::basis(applied,0)),
                                                            internal::normalize(foot_plant::basis(applied,1))};
                                swingSample->raisedPath = swingStepDetour;
                                swingSample->held = swingStepHeld;
                            }
                        }
                    }
                    leg.previousSwing = swingSample;
                } else {
                    leg.previousSwing.reset();
                    leg.landing.reset();
                }
                if (corrected) {
                    const auto addBone = [&](std::size_t joint) {
                        layer->bones.push_back({joint,asset.nodes[joint].name,pose.local[joint].rotation});
                        if (observe) diagnostics["bones"].push_back({{"index",joint},{"rotation",pose.local[joint].rotation}});
                    };
                    for (const auto joint : leg.joints) addBone(joint);
                    if (leg.toeJoint) addBone(*leg.toeJoint);
                }
                if (observe) diagnostics["feet"].push_back({{"confidence",confidence},{"planted",leg.state.planted},
                    {"weight",leg.state.weight},{"releaseDuration",leg.state.releaseDuration},
                    {"soleLift",(leg.soleLift+supportGeometryLift)*leg.state.weight},
                    {"swingLift",swingLift},
                    {"swingLead",swingLift>0 ? swingLead : 0.F},
                    {"landingPrepared",landingPrepared},{"landingRecovery",landingRecovery},
                    {"landingOffset",landingOffset},
                    {"anchor",leg.state.anchor},{"animatedSole",sole},
                    {"sole",internal::transformPosition(internal::multiply(model,pose.nodeWorldMatrices[ankle]),leg.sole)}});
                if (observe && swingStepBlocked) diagnostics["feet"].back()["swingStepBlocked"] = true;
                if (observe && leg.tangentOffset) diagnostics["feet"].back()["plantedTangentOffset"] = *leg.tangentOffset;
                if (observe && swingStepBlocked)
                    diagnostics["feet"].back()["swingStepBlockedSegment"] =
                        swingStepBlock == SwingStepBlock::FromTread ? "fromTread" : "fromPrevious";
                if (observe && swingStepDetour) diagnostics["feet"].back()["swingStepDetour"] = true;
                if (observe && swingStepForecast>0) diagnostics["feet"].back()["swingStepForecast"] = swingStepForecast;
                if (observe && swingStepDetour && swingStepRetainedTread)
                    diagnostics["feet"].back()["swingStepRetainedTread"] = *swingStepRetainedTread;
                if (observe && swingStepHeld) diagnostics["feet"].back()["swingStepHeld"] = true;
            }
            if (!layer->bones.empty()) {
                auto overlay = std::make_shared<ExpressionPose>();
                overlay->runtimeBones = std::move(layer);
                frame->expression = std::move(overlay);
                frame->expressionWeight = 1;
            }
            if (animation.springs && !animation.springs->failed)
                computedFootPoses.emplace(entity, std::make_pair(feet.meshPath, std::move(pose)));
        } catch (const std::exception& error) {
            feet.failed = true;
            errors_.push_back(error.what());
            RuntimeDiagnostics::instance().warning("presentation",error.what());
        }
    }
    for (auto& [entity, animation] : animations_) {
        if (!animation.springs || animation.springs->failed) continue;
        auto& springs = *animation.springs;
        try {
            const auto frame = std::find_if(frames_.begin(), frames_.end(),
                [&](const auto& value){return value.node == animation.node;});
            const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                [&](const auto& value){return value.id == animation.node;});
            if (frame == frames_.end() || node == scene.nodes.end()) continue;
            const auto resource = std::find_if(scene.resources.begin(), scene.resources.end(),
                [&](const auto& value){return value.id == node->resourceId;});
            if (resource == scene.resources.end())
                throw std::invalid_argument("Spring bones require a bound mesh");
            const Matrix4 model = resolveSingleNodeWorldTransform(scene, static_cast<std::size_t>(node - scene.nodes.begin()));
            const auto& cached = loadCachedPresentationMesh(resource->path);
            springs.bind(resource->path, cached.mesh, cached.animations);
            const auto shared = computedFootPoses.find(entity);
            const AssetPose* precomputed = (shared != computedFootPoses.end() && shared->second.first == resource->path)
                ? &shared->second.second : nullptr;
            springs.update(*frame, model, delta, observe, precomputed);
        } catch (const std::exception& error) {
            springs.failed = true;
            errors_.push_back(error.what());
            RuntimeDiagnostics::instance().warning("presentation",error.what());
        }
    }
}
}

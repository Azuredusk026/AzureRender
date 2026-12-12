#include "runtime/RuntimeFootPlant.hpp"

namespace azurerender {

std::shared_ptr<RuntimeFootPlant> readFootPlant(const nlohmann::json& config) {
    if (!config.is_object() || config.at("schemaVersion") != 1)
        throw std::invalid_argument("footPlant.schemaVersion must be one");
    auto result = std::make_shared<RuntimeFootPlant>();
    result->alignSlope = config.value("alignSlope",false);
    if (config.contains("pelvis")) {
        const auto& source = config.at("pelvis");
        RuntimeFootPlant::Pelvis pelvis{source.at("path"),source.value("maximumDrop",.08F),
                                        source.value("responseSeconds",.05F)};
        if (pelvis.path.empty() || !(pelvis.maximumDrop > 0 && pelvis.maximumDrop <= .3F &&
              pelvis.responseSeconds >= .001F && pelvis.responseSeconds <= .5F))
            throw std::invalid_argument("Invalid footPlant pelvis path or limits");
        result->pelvis = std::move(pelvis);
    }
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

void RuntimeFootPlant::reset() {
    if (pelvis) pelvis->drop = 0;
    previousRoot.reset();
    previouslySupported = false;
    observation = {};
    for (auto& leg : legs) {
        leg.state = {};
        leg.previousSwing.reset();
        leg.landing.reset();
        leg.tangentOffset.reset();
        leg.riserCache.reset();
        leg.patchOffset.reset();
        leg.planarContact.reset();
    }
}

void RuntimeFootPlant::bind(std::shared_ptr<const LoadedAsset> source) {
    if (mesh == source) return;
    reset();
    mesh = std::move(source);
    const auto& asset = *mesh;
    const auto find = [&asset](const std::string& name) {
        const auto test = [&name](const auto& node){return node.name == name;};
        const auto i = std::find_if(asset.nodes.begin(), asset.nodes.end(), test);
        if (i == asset.nodes.end() || i->usesMatrix || std::find_if(i+1, asset.nodes.end(), test) != asset.nodes.end())
            throw std::invalid_argument("Missing or ambiguous footPlant TRS bone: " + name);
        return static_cast<std::size_t>(i-asset.nodes.begin());
    };
    const auto bindPose = footprint ? std::optional{bindAnimationPose(asset)} : std::nullopt;
    for (auto& leg : legs) {
        std::transform(leg.names.begin(), leg.names.end(), leg.joints.begin(), find);
        if (asset.nodes[leg.joints[1]].parent != static_cast<int>(leg.joints[0]) ||
            asset.nodes[leg.joints[2]].parent != static_cast<int>(leg.joints[1]))
            throw std::invalid_argument("footPlant bones must form a direct chain");
        if (!leg.toe.empty()) {
            leg.toeJoint = find(leg.toe);
            if (asset.nodes[*leg.toeJoint].parent != static_cast<int>(leg.joints[2]))
                throw std::invalid_argument("footPlant toe must be a child of the ankle");
        }
        if (footprint) {
            const auto& soleSettings = *footprint;
            auto bound = bindFootSole(asset,*bindPose,leg.joints.back(),leg.toeJoint,
                soleSettings.minimumWeight,soleSettings.bindBand);
            leg.soleVertices = std::move(bound.sole);
            if (soleSettings.maximumTangentOffset > 0)
                leg.shoeEdges = bindShoeEdges(asset,std::move(bound.shoe));
            if (leg.soleVertices.size()<4) throw std::invalid_argument("footPlant sole footprint requires four vertices");
        }
    }
    if (pelvis) {
        const auto paths = animationSkeletonPaths(asset);
        const auto it = std::find(paths.begin(), paths.end(), pelvis->path);
        pelvis->index = static_cast<std::size_t>(it - paths.begin());
        if (it == paths.end() || asset.nodes[pelvis->index].usesMatrix)
            throw std::invalid_argument("Missing footPlant pelvis TRS path: " + pelvis->path);
        for (const auto& leg : legs) {
            int parent = asset.nodes[leg.joints[0]].parent;
            while (parent >= 0 && static_cast<std::size_t>(parent) != pelvis->index)
                parent = asset.nodes[parent].parent;
            if (parent < 0) throw std::invalid_argument("Pelvis must be an ancestor of both legs");
        }
    }
    for (const auto& entry : phases)
        if (entry.first >= asset.animations.size()) throw std::invalid_argument("Unknown footPlant clip");
}

namespace {
float contactWeight(const RuntimeFootPlant& feet, const NodeAnimationFrame& frame, std::size_t leg) {
    float confidence = 0;
    for (const auto& sample : frame.samples) {
        const auto found = feet.phases.find(sample.clip);
        if (found == feet.phases.end()) continue;
        const auto& range = found->second.ranges[leg];
        const auto& clip = feet.mesh->animations.at(sample.clip);
        const double duration = sample.duration > 0 ? sample.duration : clip.endTime - clip.startTime;
        if (duration <= 0) continue;
        const double phase = sample.loop ? std::fmod(sample.time / duration, 1.)
            : std::min(sample.time / duration, std::nextafter(1., 0.));
        const bool supports = range[0] < range[1] ? phase >= range[0] && phase < range[1]
                                                 : phase >= range[0] || phase < range[1];
        if (supports) confidence += sample.weight;
    }
    return confidence;
}
}

std::optional<std::pair<float,ecs::Entity>> FootPlantFrame::surfaceHit(const Vector3& point) const {
    const float extent = feet.probeDistance;
    const Vector3 start{point[0],point[1]+extent,point[2]};
    constexpr float radius = .005F;
    if (const auto hit = physics.sphereSweep(start,{0,-2*extent,0},radius,entity)) {
        const auto* ground = runtime.world().tryGet<game::RigidBody>(hit->entity);
        const float floor = start[1] - 2*extent*hit->fraction - radius;
        if (ground && !ground->trigger && !ground->dynamic && !ground->kinematic)
            return std::pair{floor,hit->entity};
        // A movable obstacle beside the foot may clip the probe radius while
        // the sole point itself still has a static tread directly below.
        if (supported && character && ground && ground->dynamic) {
            const float normalY = std::cos(character->maximumSlope*.01745329252F);
            const auto tread = physics.staticSurfaceCrossing(start,{0,-2*extent,0},normalY,1.001F);
            if (tread && std::abs(tread->position[1]-capsuleBase)<.09F)
                return std::pair{tread->position[1],tread->entity};
        }
    }
    return {};
}

std::optional<std::pair<float,ecs::Entity>> FootPlantFrame::nearbySurface(const Vector3& point) const {
    if (const auto hit = surfaceHit(point); hit && std::abs(hit->first-capsuleBase)<.09F) return hit;
    return {};
}

std::optional<float> FootPlantFrame::surfaceHeight(const Vector3& point) const {
    if (const auto hit = nearbySurface(point)) return hit->first;
    return {};
}


void FootPlantFrame::lowerPelvis(RuntimeBoneLayer& layer) {
    if (!feet.pelvis) return;
    auto& pelvis = *feet.pelvis;
    float requested = 0;
    for (std::size_t index = 0; supported && index < feet.legs.size(); ++index) {
        const auto& leg = feet.legs[index];
        const float confidence = contactWeight(feet,frame,index);
        if (confidence < (leg.state.planted ? settings.release : settings.acquire) ||
            (leg.state.requireSwing && !settled)) continue;
        const auto matrix = [&](std::size_t joint) {
            return internal::multiply(model, pose.nodeWorldMatrices[leg.joints[joint]]);
        };
        const auto ankle = foot_plant::origin(matrix(2));
        auto target = leg.state.anchor;
        if (!leg.state.planted) {
            const auto sole = internal::transformPosition(matrix(2), leg.sole);
            const auto floor = surfaceHeight(sole);
            if (!floor) continue;
            const auto support = footSupportTarget(ankle,*floor-sole[1]);
            if (!support) continue;
            target = *support;
        } else if (leg.patchOffset) {
            target = internal::addVectors(target, *leg.patchOffset);
        }
        if (internal::vectorLength(internal::subtract(target,ankle)) > settings.maximumCorrection) continue;
        requested = std::max(requested, requiredPelvisDrop(foot_plant::origin(matrix(0)),
            foot_plant::origin(matrix(1)), ankle, target, pelvis.maximumDrop));
    }
    pelvis.drop = smoothPelvisDrop(pelvis.drop, requested, delta, pelvis.responseSeconds);
    if (pelvis.drop < 1e-6F) { pelvis.drop = 0; return; }
    const auto& node = asset.nodes[pelvis.index];
    const auto parent = node.parent < 0 ? model : internal::multiply(model, pose.nodeWorldMatrices[node.parent]);
    auto& local = pose.local[pelvis.index];
    local.translation = internal::addVectors(local.translation,
        foot_plant::untransformVector(parent, {0,-pelvis.drop,0}));
    resolveAssetPose(asset, pose);
    layer.bones.push_back({pelvis.index,node.name,local.rotation,local.translation});
}

void FootPlantFrame::evaluate(RuntimeBoneLayer& layer, bool observe, std::uint32_t idle) {
    const auto root = foot_plant::origin(model);
    if (feet.previousRoot && internal::vectorLength(internal::subtract(root,*feet.previousRoot)) > .40F)
        feet.reset();
    feet.previousRoot = root;
    if (terrainSwing && terrainSwing->landingTransfer && character && transform && !grounded &&
        delta > 0 && delta <= .035) {
        const auto motion = physics.actualVelocity(entity);
        const float speed = std::hypot(motion[0],motion[2]);
        if (motion[1]<-.25F && (feet.previouslySupported ? speed>.3F : terrainSwing->stepAware)) {
            const float reach = std::min(.06F,std::max(.03F,-motion[1]*static_cast<float>(delta)));
            const float normalY = 1.F/std::sqrt(1.F+terrainSwing->maximumGrade*terrainSwing->maximumGrade);
            const auto surface = physics.staticFloorHeight(
                {transform->translation[0],capsuleBase-reach,transform->translation[2]},capsuleBase,normalY);
            if (feet.previouslySupported) {
                landingFloor = surface;
                landingForward = {motion[0]/speed,0,motion[2]/speed};
            } else {
                // A descending capsule can still be airborne when a toe crosses the floor.
                // Clear the sole only. Stance and pelvis still require physical support.
                approachingFloor = surface.has_value();
            }
        }
    }
    feet.previouslySupported = supported;
    const auto* animator = runtime.world().tryGet<game::Animator>(entity);
    settled = animator && animator->locomotionSpeed < .05F && std::any_of(frame.samples.begin(),
        frame.samples.end(), [idle](const auto& sample){return sample.clip == idle && sample.weight > .85F;});
    settings.overreachReleaseSeconds = settings.releaseSeconds;
    for (const auto& sample : frame.samples) {
        const auto found = feet.phases.find(sample.clip);
        if (found != feet.phases.end())
            settings.overreachReleaseSeconds += sample.weight *
                std::max(0.F, found->second.overreachReleaseSeconds - settings.releaseSeconds);
    }

    lowerPelvis(layer);
    auto& diagnostics = feet.observation;
    if (observe) {
        diagnostics["model"] = model;
        if (feet.pelvis) diagnostics["pelvisDrop"] = feet.pelvis->drop;
        diagnostics["feet"] = nlohmann::json::array();
        diagnostics["bones"] = nlohmann::json::array();
    }
    for (std::size_t index = 0; index < feet.legs.size(); ++index) {
        auto& leg = feet.legs[index];
        const auto ankle = leg.joints.back();
        const auto world = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
        const auto sole = internal::transformPosition(world,leg.sole);
        const float confidence = contactWeight(feet,frame,index);
        FootLegResult result;
        solveStance(leg, result, confidence);
        solveSwing(leg, result);
        if (result.corrected) {
            const auto addBone = [&](std::size_t joint) {
                layer.bones.push_back({joint,asset.nodes[joint].name,pose.local[joint].rotation});
                if (observe) diagnostics["bones"].push_back({{"index",joint},{"rotation",pose.local[joint].rotation}});
            };
            for (const auto joint : leg.joints) addBone(joint);
            if (leg.toeJoint) addBone(*leg.toeJoint);
        }
        if (observe) diagnostics["feet"].push_back({{"confidence",confidence},{"planted",leg.state.planted},
            {"weight",leg.state.weight},{"releaseDuration",leg.state.releaseDuration},
            {"soleLift",(leg.soleLift+result.supportGeometryLift)*leg.state.weight},
            {"swingLift",result.swingLift},
            {"swingLead",result.swingLift>0 ? result.swingLead : 0.F},
            {"landingPrepared",result.landingPrepared},{"landingRecovery",result.landingRecovery},
            {"landingOffset",result.landingOffset},
            {"anchor",leg.state.anchor},{"animatedSole",sole},
            {"sole",internal::transformPosition(internal::multiply(model,pose.nodeWorldMatrices[ankle]),leg.sole)}});
        if (observe && result.swingStepBlocked) diagnostics["feet"].back()["swingStepBlocked"] = true;
        if (observe && leg.tangentOffset) diagnostics["feet"].back()["plantedTangentOffset"] = *leg.tangentOffset;
        if (observe && result.swingStepBlocked)
            diagnostics["feet"].back()["swingStepBlockedSegment"] =
                result.swingStepBlock == SwingStepBlock::FromTread ? "fromTread" : "fromPrevious";
        if (observe && result.swingStepDetour) diagnostics["feet"].back()["swingStepDetour"] = true;
        if (observe && result.swingStepForecast>0) diagnostics["feet"].back()["swingStepForecast"] = result.swingStepForecast;
        if (observe && result.swingStepDetour && result.swingStepRetainedTread)
            diagnostics["feet"].back()["swingStepRetainedTread"] = *result.swingStepRetainedTread;
        if (observe && result.swingStepHeld) diagnostics["feet"].back()["swingStepHeld"] = true;
    }
}

} // namespace azurerender

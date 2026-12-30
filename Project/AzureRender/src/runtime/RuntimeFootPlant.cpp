#include "runtime/RuntimeFootPlant.hpp"
#include "animation/FootPlantSurface.hpp"
#include "scene/SurfaceContacts.hpp"
#include "animation/OzzLegIK.hpp"
#include <set>

namespace azurerender {
using namespace internal;
using nlohmann::json;

std::shared_ptr<RuntimeFootPlant> readFootPlant(const json& config) {
    if (config.at("schemaVersion") != 1) throw std::invalid_argument("Invalid footPlant schema");
    auto feet = std::make_shared<RuntimeFootPlant>();
    const auto range = [](const json& src, const char* name, float fallback, float low, float high) {
        const float value = src.value(name,fallback);
        if (!(value >= low && value <= high)) throw std::invalid_argument(std::string("Invalid footPlant.")+name);
        return value;
    };
    auto& s = feet->settings;
    s.acquire = range(config,"acquire",s.acquire,.001F,1);
    s.release = range(config,"release",s.release,0,std::nextafter(s.acquire,0.F));
    s.releaseSeconds = range(config,"releaseSeconds",s.releaseSeconds,.001F,.5F);
    s.maximumCorrection = range(config,"maximumCorrection",s.maximumCorrection,.001F,.6F);
    if (const auto p=config.find("bendLimits"); p!=config.end()) {
        if (!p->is_object()) throw std::invalid_argument("Expected footPlant.bendLimits object");
        auto& limits=feet->bendLimits.emplace();
        limits.minimumDegrees=range(*p,"minimumDegrees",limits.minimumDegrees,0.F,60.F);
        limits.maximumCorrectionDegrees=range(*p,"maximumCorrectionDegrees",limits.maximumCorrectionDegrees,.1F,90.F);
        limits.correctionDegreesPerSecond=range(*p,"correctionDegreesPerSecond",limits.correctionDegreesPerSecond,1.F,3600.F);
        limits.anticipationSeconds=range(*p,"anticipationSeconds",0.F,0.F,.12F);
        limits.swingPreviewSeconds=range(*p,"swingPreviewSeconds",0.F,0.F,.2F);
    }
    feet->probeDistance = range(config,"probeDistance",feet->probeDistance,.001F,.4F);
    feet->soleClearance = range(config,"soleClearance",0.F,0.F,.015F);
    feet->alignSlope = config.value("alignSlope",false);
    if (const auto p = config.find("pelvis"); p != config.end()) {
        feet->pelvis = RuntimeFootPlant::Pelvis{p->at("path"),range(*p,"maximumDrop",.08F,.001F,.3F),
                                             range(*p,"responseSeconds",.05F,.001F,.5F)};
    }
    if (const auto f = config.find("soleFootprint"); f != config.end() && f->contains("swingClearance")) {
        const auto& swing = f->at("swingClearance");
        feet->swingLift = range(swing,"maximumLift",.15F,.001F,.2F);
        feet->swingGrade = range(swing,"maximumGrade",.08F,.001F,1.F);
        feet->landingTransfer = swing.value("landingTransfer",false);
    }
    const auto& legs = config.at("legs");
    if (!legs.is_array() || legs.size()!=2) throw std::invalid_argument("Expected two footPlant legs");
    std::set<std::string> uniqueJoints;
    for (std::size_t i=0; i<2; ++i) {
        auto& dst = feet->legs[i];
        dst.names = legs[i].at("joints").get<decltype(dst.names)>();
        for (const auto& name : dst.names)
            if (name.empty() || !uniqueJoints.insert(name).second) throw std::invalid_argument("Duplicate footPlant joint");
        dst.markers.push_back(legs[i].at("sole").get<Vector3>());
        dst.markers.push_back(legs[i].value("heel",dst.markers.front()));
        dst.toeName=legs[i].value("toe",std::string{});
        for (auto [field,out] : {std::pair{"supportOffsets",&dst.markers}, {"toeSupportOffsets",&dst.toeMarkers}}) {
            if (const auto points=legs[i].find(field); points!=legs[i].end()) {
                if (!points->is_array() || points->size()>16) throw std::invalid_argument("Invalid footPlant support offsets");
                for (const auto& point : *points) out->push_back(point.get<Vector3>());
            }
            for (const auto& marker : *out)
                if (!std::isfinite(dot(marker,marker))) throw std::invalid_argument("Invalid sole marker");
        }
    }
    for (const auto& c : config.at("contacts")) {
        RuntimeFootPlant::ClipContact phases{{c.at("left"),c.at("right")},
            range(c,"overreachReleaseSeconds",0.F,0.F,.5F)};
        for (const auto& interval : phases.ranges)
            if (!(interval[0]>=0 && interval[0]<1 && interval[1]>=0 && interval[1]<=1 && interval[0]!=interval[1]))
                throw std::invalid_argument("Invalid footPlant phase interval");
        if (!feet->phases.emplace(c.at("clip").get<unsigned>(),phases).second)
            throw std::invalid_argument("Duplicate footPlant clip");
    }
    return feet;
}

void RuntimeFootPlant::reset() {
    previousRoot.reset();
    wasSupported=false;
    if (pelvis) pelvis->drop=0;
    for (auto& leg : legs) {
        leg.state={};
        leg.bend={};
        leg.prepared=false;
    }
}

void RuntimeFootPlant::bind(std::shared_ptr<const LoadedAsset> source) {
    if (source==mesh) return;
    const auto paths = animationSkeletonPaths(*source);
    const auto bind = bindAnimationPose(*source);
    Vector3 forward{};
    for (auto& leg : legs) {
        const auto find = [&](const std::string& name, std::optional<std::size_t> parent) {
            std::size_t found = paths.size();
            for (std::size_t j=0; j<paths.size(); ++j) if (paths[j]==name || source->nodes[j].name==name) {
                if (found!=paths.size()) throw std::invalid_argument("Ambiguous footPlant joint: "+name);
                found=j;
            }
            if (found==paths.size() || source->nodes[found].usesMatrix ||
                (parent && source->nodes[found].parent!=static_cast<int>(*parent)))
                throw std::invalid_argument("Invalid footPlant TRS chain: "+name);
            return found;
        };
        for (unsigned i=0; i<3; ++i)
            leg.joints[i]=find(leg.names[i],i ? std::optional{leg.joints[i-1]} : std::nullopt);
        if (!leg.toeName.empty()) leg.toeJoint=find(leg.toeName,leg.joints[2]);
        if (!leg.toeMarkers.empty() && !leg.toeJoint) throw std::invalid_argument("Missing footPlant toe binding");
        const auto& ankle = bind.nodeWorldMatrices[leg.joints[2]];
        forward=addVectors(forward,subtract(transformPosition(ankle,leg.markers[0]),transformPosition(ankle,leg.markers[1])));
    }
    forward[1]=0;
    pole = vectorLength(forward)>.001F ? normalize(forward) : Vector3{0,0,1};
    for (auto& leg : legs) {
        const auto axes = ozz_leg::calibrate(bind, leg.joints, pole);
        if (!axes) throw std::invalid_argument("Invalid footPlant bind axes");
        leg.kneeAxis=axes->kneeAxis;
        leg.forward=axes->footForward;
        leg.up=axes->footUp;
    }
    if (pelvis) {
        const auto i=std::find(paths.begin(),paths.end(),pelvis->path);
        if (i==paths.end() || source->nodes[i-paths.begin()].usesMatrix)
            throw std::invalid_argument("Invalid footPlant pelvis");
        pelvis->index=i-paths.begin();
        for (const auto& leg : legs) {
            int j=source->nodes[leg.joints[0]].parent;
            while (j>=0 && j!=static_cast<int>(pelvis->index)) j=source->nodes[j].parent;
            if (j<0) throw std::invalid_argument("FootPlant pelvis must parent both legs");
        }
    }
    for (const auto& entry : phases)
        if (entry.first>=source->animations.size()) throw std::invalid_argument("Unknown footPlant clip");
    mesh=std::move(source);
    reset();
}

void FootPlantFrame::evaluate(RuntimeBoneLayer& layer, bool observe, std::uint32_t idle,
                              scene::SurfaceContacts* contacts) {
    const auto root=foot_plant::origin(model);
    if (feet.previousRoot && vectorLength(subtract(root,*feet.previousRoot))>.4F) feet.reset();
    feet.previousRoot=root;
    const auto* actor=runtime.world().tryGet<game::Character>(entity);
    const auto* transform=runtime.world().tryGet<ecs::TransformComponent>(entity);
    if (!actor || !transform) return;
    const bool supported=physics.grounded(entity);
    const bool sliding=supported && contacts && contacts->motion.sliding;
    const auto platform=physics.groundVelocity(entity);
    const auto motion=physics.actualVelocity(entity);
    const Vector3 horizontal{motion[0],0,motion[2]};
    const float speed=vectorLength(horizontal);
    const float capsuleBase=transform->translation[1]+actor->centerOffset-actor->radius-actor->halfHeight;
    const bool takingOff=!supported && feet.wasSupported && motion[1]>.25F;
    const bool nearLanding=feet.landingTransfer && delta>0 && delta<=.035 && motion[1]<-.25F;
    const bool steppingOff=nearLanding && !supported && feet.wasSupported && speed>.3F;
    const float ceiling=supported || steppingOff ? capsuleBase+actor->stepHeight : capsuleBase;
    feet.wasSupported=supported;
    const float slope=std::cos(actor->maximumSlope*.01745329252F);
    const float minimumY=std::max(slope,1.F/std::sqrt(1.F+feet.swingGrade*feet.swingGrade));
    auto settings=feet.settings;
    settings.overreachReleaseSeconds=settings.releaseSeconds;
    std::array<LegInput,2> inputs{};
    const auto* animator=runtime.world().tryGet<game::Animator>(entity);
    bool settled=false;
    for (const auto& sample : frame.samples) {
        settled |= animator && animator->locomotionSpeed<.05F && sample.clip==idle && sample.weight>.85F;
        const auto found=feet.phases.find(sample.clip);
        if (found==feet.phases.end()) continue;
        const auto& clip=feet.mesh->animations.at(sample.clip);
        const double duration=sample.duration>0 ? sample.duration : clip.endTime-clip.startTime;
        if (duration<=0) continue;
        const double phase=sample.loop ? std::fmod(sample.time/duration,1.) :
            std::min(sample.time/duration,std::nextafter(1.,0.));
        for (unsigned i=0; i<2; ++i) {
            const auto range=found->second.ranges[i];
            const auto contact=[&](double t) {
                return range[0]<range[1] ? t>=range[0] && t<range[1] : t>=range[0] || t<range[1];
            };
            if (contact(phase)) inputs[i].confidence+=sample.weight;
            if (feet.bendLimits && feet.bendLimits->anticipationSeconds>0) {
                const double t=phase+feet.bendLimits->anticipationSeconds/duration;
                if (contact(sample.loop ? std::fmod(t,1.) : std::min(t,std::nextafter(1.,0.))))
                    inputs[i].upcoming+=sample.weight;
            }
        }
        settings.overreachReleaseSeconds+=sample.weight*std::max(0.F,found->second.overreachReleaseSeconds-settings.releaseSeconds);
    }
    // A wide idle stance on a slope can exceed the 7 cm gait probe gate.
    // Give both solvers the same reachable target only after movement stops.
    const bool resting=contacts && supported && !sliding && feet.alignSlope && speed<.15F &&
                       inputs[0].confidence>=settings.acquire && inputs[1].confidence>=settings.acquire;
    for (unsigned i=0; i<2; ++i) {
        auto& leg=feet.legs[i];
        const auto ankle=multiply(model,pose.nodeWorldMatrices[leg.joints[2]]);
        auto& in=inputs[i];
        in.ankle=foot_plant::origin(ankle);
        in.sole=transformPosition(ankle,leg.markers[0]);
        if (sliding) leg.state.planted=false;
        if (supported || nearLanding || takingOff)
            in.contact=query(leg,ceiling,sliding || (supported && in.confidence>=settings.acquire) ? slope : minimumY);
        if (resting && in.contact && in.contact->primaryLift &&
            std::abs(in.contact->height()-capsuleBase)<=settings.maximumCorrection &&
            std::abs(in.contact->lift)<=settings.maximumCorrection)
            in.restingAnchor=addVectors(in.ankle,{0,in.contact->lift,0});
        if (supported && leg.state.planted) leg.state.anchor=addVectors(leg.state.anchor,scaleVector(platform,static_cast<float>(delta)));
    }
    const auto drop=pelvisDrop(inputs);
    if (observe) feet.observation={{"model",model},{"pelvisDrop",drop},{"feet",json::array()},{"bones",json::array()}};
    const auto publishBone=[&](std::size_t index,std::optional<Vector3> translation={}) {
        const auto& rotation=pose.local[index].rotation;
        layer.bones.push_back({index,feet.mesh->nodes[index].name,rotation,translation});
        if (!observe) return;
        json record={{"index",index},{"rotation",rotation}};
        if (translation) record["translation"]=*translation;
        feet.observation["bones"].push_back(std::move(record));
    };
    if (feet.pelvis && drop>1e-6F)
        publishBone(feet.pelvis->index,pose.local[feet.pelvis->index].translation);
    for (unsigned i=0; i<2; ++i) {
        auto& leg=feet.legs[i];
        const auto& in=inputs[i];
        auto target=in.contact && supported && std::abs(in.contact->height()-capsuleBase)<.09F &&
            in.contact->primaryLift && footSupportTarget(in.ankle,*in.contact->primaryLift) ?
            footSupportTarget(in.ankle,in.contact->lift) : std::nullopt;
        if (in.restingAnchor) target=in.restingAnchor;
        if (sliding && in.contact)
            target=addVectors(in.ankle,{0,std::clamp(in.contact->lift,-settings.maximumCorrection,
                                                      settings.maximumCorrection),0});
        const auto ankleFrame=multiply(model,pose.nodeWorldMatrices[leg.joints[2]]);
        const auto current=foot_plant::origin(ankleFrame);
        const bool was=leg.state.planted;
        auto reachableAnchor=leg.state.anchor;
        if (feet.pelvis) reachableAnchor[1]+=feet.pelvis->maximumDrop-feet.pelvis->drop;
        bool reachable=!was || foot_plant::canReachAnchor(pose,leg.joints,model,leg.state.anchor) ||
            (feet.pelvis && foot_plant::canReachAnchor(pose,leg.joints,model,reachableAnchor));
        std::optional<foot_plant::BendRange> bend;
        if (feet.bendLimits) {
            const auto joint=[&](std::size_t slot) {
                return foot_plant::origin(pose.nodeWorldMatrices[leg.joints[slot]]);
            };
            bend=foot_plant::BendRange::make(joint(0),joint(1),joint(2),*feet.bendLimits,leg.bend.correction,delta);
            const auto accepts=[&](const Vector3& point) {
                return bend && bend->accepts(foot_plant::untransformPoint(model,point));
            };
            if (target && !accepts(*target)) target.reset();
            if (was) {
                const auto locked=addVectors(leg.state.anchor,leg.bend.soleFromAnchor);
                if (!accepts(leg.state.anchor) || vectorLength(subtract(locked,in.sole))>settings.maximumCorrection)
                    reachable=false;
            }
        }
        auto lock=sliding ? foot_plant::movingSupport(leg.state,target,in.confidence,delta,settings.releaseSeconds) :
            advanceFootPlant(leg.state,current,target,in.confidence,supported,delta,settings,settled || resting,reachable);
        if (feet.bendLimits && lock && !leg.state.planted) {
            // Carry the last achieved correction across steps and turns. The old support may
            // already be below the new floor or behind the character.
            if (was) leg.state.releaseOffset=leg.bend.appliedOffset;
            const auto position=addVectors(current,leg.state.releaseOffset);
            if (bend) lock->position=transformPosition(model,bend->release(foot_plant::untransformPoint(model,position)));
            else lock.reset();
        }
        if (!was && leg.state.planted) {
            leg.lockedForward=normalize(subtract(transformPosition(ankleFrame,leg.forward),current));
            leg.lockedUp=feet.alignSlope && in.contact ? in.contact->normal :
                normalize(subtract(transformPosition(ankleFrame,leg.up),current));
            if (leg.toeJoint) leg.lockedToe=pose.local[*leg.toeJoint].rotation;
        }
        float lift=0;
        float stanceLift=0;
        bool corrected=false;
        bool recovery=false;
        float shift=0;
        float upcomingLift=0;
        const bool releaseSwing=!supported && !lock && bend &&
            leg.bend.releaseSwing(*feet.bendLimits,delta);
        if (feet.bendLimits && feet.bendLimits->swingPreviewSeconds>0) {
            const auto previous=leg.bend.lastSole;
            leg.bend.lastSole=supported ? std::optional{in.sole} : std::nullopt;
            const bool descending=in.confidence>=settings.acquire && motion[1]<platform[1]-.05F;
            if (bend && !lock && previous && supported && feet.swingLift>0 &&
                (in.confidence<settings.acquire || descending)) {
                const float reach=vectorLength(subtract(current,transformPosition(model,bend->hip)));
                const auto advance=foot_plant::swingDisplacement(in.sole,*previous,motion,platform,delta,
                    feet.bendLimits->swingPreviewSeconds,reach,descending);
                if (vectorLength(advance)>.001F) {
                    for (const float portion : {.5F,1.F}) {
                        auto offset=scaleVector(advance,portion);
                        // Center the vertical probe on the walkable part of a
                        // rise. Compute height relative to the unshifted foot.
                        offset[1]=capsuleBase+actor->stepHeight*.5F-in.sole[1];
                        const auto edge=query(leg,ceiling,minimumY,offset);
                        if (edge && edge->height()>capsuleBase+feet.soleClearance+.001F &&
                            edge->height()<=ceiling+.001F)
                            upcomingLift=std::max(upcomingLift,edge->lift+offset[1]+.001F);
                    }
                }
            }
        }
        if (lock) {
            corrected=solve(leg,*lock,true);
            if (corrected && supported && (!was || !leg.state.planted)) {
                // The release weight is applied by IK after the positional
                // clamp. Bound the remaining bend of the resulting pose too.
                if (bend && feet.bendLimits->swingPreviewSeconds>0 && !leg.state.planted) {
                    const auto at=foot_plant::origin(multiply(model,pose.nodeWorldMatrices[leg.joints[2]]));
                    const auto currentAnkle=foot_plant::untransformPoint(model,at);
                    const auto up=foot_plant::untransformVector(model,{0,1,0});
                    const float carry=bend->remainingLift(currentAnkle,normalize(up))/vectorLength(up);
                    if (carry>1e-5F && carry<=feet.swingLift)
                        solve(leg,{addVectors(at,{0,carry,0}),1.F},false);
                }
                const auto gap=query(leg,ceiling,slope);
                if (gap && ((!was && leg.state.planted) ||
                            (!leg.state.planted && feet.swingLift>0 && gap->lift>0))) {
                    const float limit=leg.state.planted ? settings.maximumCorrection : feet.swingLift;
                    const float correction=std::clamp(gap->lift+.0005F,-limit,limit);
                    const auto at=foot_plant::origin(multiply(model,pose.nodeWorldMatrices[leg.joints[2]]));
                    const auto adjusted=addVectors(at,{0,correction,0});
                    if (solve(leg,{adjusted,sliding ? lock->weight : 1.F},false)) {
                        stanceLift=correction;
                        if (leg.state.planted) leg.state.anchor=adjusted;
                    }
                }
            }
        }
        else if (feet.swingLift>0 && (releaseSwing || upcomingLift>0 || (in.contact && in.contact->lift>0) ||
                 (bend && supported && (leg.bend.correction>0 || in.upcoming>=settings.acquire)))) {
            const bool collision=in.contact && in.contact->lift>0;
            lift=collision ? std::min(in.contact->lift+.001F,feet.swingLift) : 0.F;
            Vector3 offset{};
            if (collision && supported && leg.prepared && speed>.3F) {
                const float advance=std::min(.06F,2.F*speed*static_cast<float>(delta));
                const auto forward=scaleVector(horizontal,advance/speed);
                const auto next=query(leg,ceiling,minimumY,forward);
                if (next && next->lift<in.contact->lift &&
                    !physics.sphereSweep(current,forward,.015F,entity)) {
                    offset=forward;
                    lift=std::clamp(next->lift+.0005F,0.F,feet.swingLift);
                    shift=advance;
                    recovery=true;
                }
            }
            if (bend && (supported || releaseSwing)) {
                const auto up=foot_plant::untransformVector(model,{0,1,0});
                const auto point=foot_plant::untransformPoint(model,addVectors(current,offset));
                if (upcomingLift>0) {
                    const float change=leg.bend.correction+
                        feet.bendLimits->correctionDegreesPerSecond*static_cast<float>(delta);
                    const float allowed=bend->swingLift(point,normalize(up),change)/vectorLength(up);
                    lift=std::max(lift,std::min({upcomingLift,allowed,feet.swingLift}));
                }
                if (leg.bend.correction>0) {
                    const auto carried=bend->remainingLift(point,normalize(up))/vectorLength(up);
                    const auto angle=leg.bend.releasedAngle(*feet.bendLimits,delta);
                    const auto eased=angle>0 ? bend->swingLift(point,normalize(up),angle)/vectorLength(up) : 0.F;
                    lift=std::max(lift,std::min(std::max(carried,eased),feet.swingLift));
                }
                if (supported && in.confidence<settings.acquire && in.upcoming>=settings.acquire) {
                    // Look ahead in support-relative space. A vertical ray at the
                    // current toe only notices a step after the toe crosses it.
                    const auto relative=subtract(horizontal,Vector3{platform[0],0,platform[2]});
                    const auto advance=scaleVector(relative,std::min(feet.bendLimits->anticipationSeconds,
                        feet.probeDistance/std::max(.001F,vectorLength(relative))));
                    const auto approaching=query(leg,ceiling,slope,advance);
                    if (approaching && std::abs(approaching->height()-capsuleBase)<.09F) {
                        const auto allowed=bend->previewLift(point,normalize(up))/vectorLength(up);
                        lift=std::max(lift,std::min({approaching->lift,allowed,feet.swingLift}));
                    }
                }
            }
            offset[1]=lift;
            if (lift>1e-6F || shift>0 || !feet.bendLimits)
                corrected=solve(leg,{addVectors(current,offset),1},false);
        }
        leg.prepared=corrected && steppingOff && lift>0;
        if (feet.bendLimits) {
            const auto applied=foot_plant::origin(pose.nodeWorldMatrices[leg.joints[2]]);
            leg.bend.appliedOffset=subtract(transformPosition(model,applied),current);
            if (!was && leg.state.planted) {
                const auto sole=transformPosition(multiply(model,pose.nodeWorldMatrices[leg.joints[2]]),leg.markers[0]);
                leg.bend.soleFromAnchor=subtract(sole,leg.state.anchor);
            }
            leg.bend.correction=bend && corrected && (supported || releaseSwing) ? bend->applied(applied) : 0.F;
        }
        if (corrected) {
            for (const auto joint : leg.joints) publishBone(joint);
            if (lock && leg.toeJoint) publishBone(*leg.toeJoint);
        }
        if (contacts) {
            const auto ankle = multiply(model, pose.nodeWorldMatrices[leg.joints[2]]);
            auto& sole = contacts->soles[i];
            sole.heel = transformPosition(ankle, leg.markers[1]);
            sole.forefoot = transformPosition(ankle, leg.markers[0]);
            // A moving support can ride on the heel while the forefoot probe
            // crosses an edge. Use the point and normal of the same hit.
            sole.down = supported && in.confidence >= settings.acquire && in.contact &&
                        (sliding ? leg.state.weight >= settings.acquire : in.contact->primaryLift.has_value()) &&
                        foot_plant::soleTouches(in.contact->position,feet.soleClearance,in.contact->normal,
                                                sole.heel,sole.forefoot);
            if (sole.down)
                sole.toeRise = dot(subtract(sole.forefoot, sole.heel), in.contact->normal);
        }
        if (observe) feet.observation["feet"].push_back({{"confidence",in.confidence},{"planted",leg.state.planted},
            {"weight",leg.state.weight},{"releaseDuration",leg.state.releaseDuration},
            {"soleLift",stanceLift+(takingOff && corrected ? lift : 0.F)},{"swingLift",corrected && !takingOff ? lift : 0.F},
            {"landingPrepared",leg.prepared},{"landingRecovery",corrected && recovery},{"landingOffset",corrected ? shift : 0},
            {"anchor",leg.state.anchor},{"animatedSole",in.sole},{"sole",transformPosition(
                multiply(model,pose.nodeWorldMatrices[leg.joints[2]]),leg.markers[0])}});
        if (observe && contacts) {
            auto& sample = feet.observation["feet"].back();
            sample["heel"] = contacts->soles[i].heel;
            sample["down"] = contacts->soles[i].down;
        }
    }
    if (observe && contacts) {
        const auto& motion = contacts->motion;
        feet.observation["surface"] = {{"sliding", motion.sliding}, {"charge", motion.charge},
            {"pulseCenter", motion.pulseCenter}, {"pulseStrength", motion.pulseStrength},
            {"pulseAge", motion.pulseAge}, {"grounded", contacts->grounded}, {"speed", contacts->speed}};
    }
}

} // namespace azurerender

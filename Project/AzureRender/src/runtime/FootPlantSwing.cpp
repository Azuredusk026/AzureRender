#include "runtime/RuntimeFootPlant.hpp"

namespace azurerender {

void FootPlantFrame::solveSwing(RuntimeFootPlant::Leg& leg, FootLegResult& result) {
    const auto ankle = leg.joints.back();
    if ((supported || landingFloor || approachingFloor) && !leg.state.planted && terrainSwing) {
        const auto& swing = *terrainSwing;
        float lift = 0;
        Vector3 extraOffset{};
        std::optional<RuntimeFootPlant::Leg::SwingSample> swingSample;
        if (swing.stepAware) {
            const auto patch = soleContactPatch(asset,pose,model,frame.morph,leg.soleVertices);
            const float ceiling = approachingFloor ? capsuleBase : capsuleBase+std::max(.09F,character->stepHeight);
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
                    result.landingPrepared = true;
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
                        result.landingRecovery = true;
                        result.landingOffset = correction.forward;
                    }
                } else {
                    leg.landing.reset();
                }
            }
            if (supported && !result.landingRecovery && lift == 0 && leg.previousSwing) {
                result.swingLead = swingStepLead(patch,internal::subtract(freeAnkle,leg.previousSwing->ankle),
                    swing,groundBelow);
                lift = result.swingLead;
            }
            if (supported) swingSample = RuntimeFootPlant::Leg::SwingSample{freeAnkle,patch};
            const bool wasHeld = leg.previousSwing && leg.previousSwing->held;
            if (grounded && !result.landingRecovery && (lift > 0 || wasHeld)) {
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
                    const float clearedLift = swingStepSweepLift(patch,previous,lift,treadLift,blocked,&result.swingStepBlock);
                    result.swingStepBlocked = clearedLift < lift;
                    lift = clearedLift;
                    result.swingLead = std::min(result.swingLead,lift);
                    if ((result.swingStepBlocked || wasHeld) && previous) {
                        const auto regions = soleContactPatch<true>(asset,pose,model,frame.morph,leg.soleVertices);
                        const float depth = solePatchDepth(regions,groundBelow);
                        result.swingStepForecast = swingStepForecastDepth(regions,
                            internal::subtract(freeAnkle,leg.previousSwing->ankle),swing,groundBelow);
                        const float required = std::max(depth,result.swingStepForecast);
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
                                solePatchDepth(soleContactPatch<true>(asset,candidate,model,frame.morph,leg.soleVertices),
                                               floor) > .0001F) return false;
                            const auto end = soleContactPatch(asset,candidate,model,frame.morph,leg.soleVertices);
                            const bool clear = lowerPath ? swingStepTreadPathClear(*previous,end,blocked) :
                                swingStepRaisedPathClear(*previous,end,swing.maximumLift,blocked);
                            if (!clear) return false;
                            pose = std::move(candidate);
                            lift = std::max(0.F,goal[1]-freeAnkle[1]);
                            result.swingStepDetour = true;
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
                        if (!result.swingStepDetour && leg.previousSwing->raisedPath &&
                            (wasHeld || required+poseMargin>swing.maximumLift)) {
                            result.swingStepRetainedTread = swingStepPriorTread(*previous,swing.maximumLift,
                                [&](const Vector3& sample,float top) {
                                    return physics.staticFloorHeight(sample,std::min(top,ceiling),normalY);
                                });
                        }
                        const auto endpointFloor = [&](const Vector3& point) {
                            if (!result.swingStepRetainedTread) return groundBelow(point);
                            const auto& ankle=leg.previousSwing->ankle;
                            const float distance=std::hypot(point[0]-ankle[0],point[2]-ankle[2]);
                            const float top=*result.swingStepRetainedTread+.006F+distance*swing.maximumGrade;
                            return physics.staticFloorHeight(point,std::min(top,ceiling),normalY);
                        };
                        if (result.swingStepRetainedTread && !tryLift(solePatchDepth(regions,endpointFloor),endpointFloor,true)) {
                            const auto& last = *leg.previousSwing;
                            auto advance = internal::subtract(freeAnkle,last.appliedAnkle);
                            advance[1] = 0;
                            for (const float fraction : {.75F,.5F,.25F,0.F}) {
                                const auto goal = internal::addVectors(last.appliedAnkle,internal::scaleVector(advance,fraction));
                                if (internal::vectorLength(internal::subtract(goal,freeAnkle)) > settings.maximumCorrection ||
                                    !tryPose(goal,last.appliedAxes,endpointFloor,true)) continue;
                                result.swingStepHeld = true;
                                break;
                            }
                        }
                    }
                }
            }
        } else {
            const auto lowest = lowestFootSole(asset,pose,model,frame.morph,leg.soleVertices);
            if (lowest.position[1] < capsuleBase+.09F)
                lift = swingSoleLift(lowest.position,swing,[&](const Vector3& p){return surfaceHeight(p);});
        }
        if (lift > 0 || result.landingOffset > 0 || result.swingStepDetour) {
            const auto freeAnkle = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
            const std::array<Vector3,2> axes{internal::normalize(foot_plant::basis(freeAnkle,0)),
                                            internal::normalize(foot_plant::basis(freeAnkle,1))};
            auto lifted = internal::addVectors(foot_plant::origin(freeAnkle),extraOffset);
            lifted[1] += lift;
            if (result.swingStepDetour || foot_plant::constrainLeg(asset,pose,leg.joints,model,{lifted,1},axes)) {
                result.swingLift = lift;
                result.corrected = true;
                if (leg.landing)
                    leg.landing->ankleY = foot_plant::origin(internal::multiply(model,pose.nodeWorldMatrices[ankle]))[1];
                if (swingSample) {
                    swingSample->patch = soleContactPatch(asset,pose,model,frame.morph,leg.soleVertices);
                    const auto applied = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
                    swingSample->appliedAnkle = foot_plant::origin(applied);
                    swingSample->appliedAxes = {internal::normalize(foot_plant::basis(applied,0)),
                                                internal::normalize(foot_plant::basis(applied,1))};
                    swingSample->raisedPath = result.swingStepDetour;
                    swingSample->held = result.swingStepHeld;
                }
            }
        }
        leg.previousSwing = swingSample;
    } else {
        leg.previousSwing.reset();
        leg.landing.reset();
    }
}

} // namespace azurerender

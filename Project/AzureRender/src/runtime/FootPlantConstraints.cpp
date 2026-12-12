#include "runtime/RuntimeFootPlant.hpp"

namespace azurerender {
namespace {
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

void FootPlantFrame::solveStance(RuntimeFootPlant::Leg& leg, FootLegResult& result, float confidence) {
    const auto ankle = leg.joints.back();
    const auto world = internal::multiply(model,pose.nodeWorldMatrices[ankle]);
    const auto animated = foot_plant::origin(world);
    const auto sole = internal::transformPosition(world,leg.sole);
    const bool wasPlanted = leg.state.planted;
    std::optional<Vector3> floorTarget;
    std::optional<float> ankleFloor;
    std::optional<foot_plant::Rotation> slope;
    if (supported && !wasPlanted && (!leg.state.requireSwing || settled) &&
        leg.state.weight == 0 && confidence >= feet.settings.acquire) {
        if (const auto floor = surfaceHeight(sole)) {
            float lift = *floor - sole[1];
            if (leg.heel) {
                const auto heel = internal::transformPosition(world,*leg.heel);
                if (const auto heelFloor = surfaceHeight(heel)) lift = std::max(lift,*heelFloor-heel[1]);
            }
            if (feet.alignSlope && character) {
                auto start = sole;
                start[1] += feet.probeDistance;
                const auto normalY = std::cos(character->maximumSlope*.01745329252F);
                const auto hit = physics.staticSurfaceCrossing(start,{0,-2*feet.probeDistance,0},normalY,1.001F);
                if (hit && std::abs(hit->position[1]-*floor)<.006F) {
                    slope = foot_plant::between({0,1,0},hit->normal);
                    const auto offset = foot_plant::rotate(*slope,internal::subtract(sole,animated));
                    lift = hit->position[1]-animated[1]-offset[1];
                }
            }
            floorTarget = animated;
            (*floorTarget)[1] += std::clamp(lift,-.07F,.07F);
            if (feet.footprint && !slope) {
                const auto lowest = lowestFootSole(asset,pose,model,frame.morph,leg.soleVertices);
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
        // Retain the lock while a bounded pelvis adjustment converges.
        if (!anchorInReach && feet.pelvis) {
            auto reachable = locked;
            reachable[1] += feet.pelvis->maximumDrop - feet.pelvis->drop;
            anchorInReach = foot_plant::canReachAnchor(pose,leg.joints,model,reachable);
        }
    }
    auto target = advanceFootPlant(leg.state,animated,floorTarget,confidence,supported,delta,settings,
                                   settled,anchorInReach,resolvedAnchor);
    if (leg.state.planted && !wasPlanted) {
        leg.axes = {internal::normalize(foot_plant::basis(world,0)),
                    internal::normalize(foot_plant::basis(world,1))};
        if (slope) for (auto& axis : leg.axes) axis = foot_plant::rotate(*slope,axis);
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
            result.supportGeometryLift = (*leg.patchOffset)[1];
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
                const auto patch = soleContactPatch<true>(asset,candidate,model,frame.morph,leg.soleVertices);
                heldPlane = confirmPlanarSoleSupport(patch,previousSurface,
                    [&](const Vector3& point) { return contact.plane.heightAt(point); });
                if (heldPlane) {
                    pose = std::move(candidate);
                    result.supportGeometryLift = (*leg.patchOffset)[1];
                }
            }
        }
        result.corrected = heldPlane || apply(pose,*target,releasingPatch ? leg.patchAxes : leg.axes);
        if (!heldPlane) leg.planarContact.reset();
        if (!heldPlane && result.corrected && leg.state.planted && feet.footprint) {
            leg.patchOffset.reset();
            const auto patch = soleContactPatch<true>(asset,pose,model,frame.morph,leg.soleVertices);
            const float remaining = std::max(0.F,feet.footprint->maximumLift-leg.soleLift);
            const float depth = solePatchDepth(patch,[&](const Vector3& p){return surfaceHeight(p);});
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
                                const auto trial = soleContactPatch<true>(asset,candidate,model,frame.morph,leg.soleVertices);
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
                if (leg.riserCache && leg.riserCache->sceneRevision == runtime.sceneRevision()
                    && leg.riserCache->morph == frame.morph
                    && nearVec(leg.riserCache->goalPos, goal.position)
                    && nearMat(leg.riserCache->ankleWorld, curAnkleWorld)) {
                    leg.tangentOffset = leg.riserCache->result;
                    if (leg.tangentOffset) applyRiserCandidate(pose, *leg.tangentOffset);
                } else {
                    leg.tangentOffset = correctPlantedRiser(asset,pose,model,frame.morph,leg,physics,
                        std::max(.09F,character->stepHeight),floorNormalY,tangentLimit,applyRiserCandidate);
                    leg.riserCache = RuntimeFootPlant::Leg::RiserCache{
                        runtime.sceneRevision(), curAnkleWorld, goal.position, frame.morph, leg.tangentOffset};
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
                result.supportGeometryLift = (*leg.patchOffset)[1];
            }
        }
    }
}

} // namespace azurerender

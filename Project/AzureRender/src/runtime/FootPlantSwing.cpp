#include "runtime/RuntimeFootPlant.hpp"

namespace azurerender {
using namespace internal;

std::optional<FootPlantFrame::Contact> FootPlantFrame::query(
    const RuntimeFootPlant::Leg& leg, float ceiling, float normalY, Vector3 offset) const {
    std::optional<Contact> best;
    std::optional<float> primary;
    const auto sample=[&](std::size_t joint,const std::vector<Vector3>& markers) {
        const auto space=multiply(model,pose.nodeWorldMatrices[joint]);
        for (const auto& marker : markers) {
            const auto point=addVectors(transformPosition(space,marker),offset);
            const float start=std::min(ceiling+.015F,point[1]+feet.probeDistance);
            const float end=point[1]-feet.probeDistance;
            if (start<=end) continue;
            const auto hit=physics.staticSurfaceCrossing({point[0],start,point[2]},{0,end-start,0},normalY,1.001F);
            if (!hit) continue;
            // Preserve the marker's XZ position as the ankle pitches.
            const float lift=hit->position[1]-point[1]+feet.soleClearance;
            if (joint==leg.joints[2] && &marker==markers.data()) primary=lift;
            if (!best || lift>best->lift)
                best=Contact{lift,hit->position[1],hit->normal,{}};
        }
    };
    sample(leg.joints[2],leg.markers);
    if (leg.toeJoint) sample(*leg.toeJoint,leg.toeMarkers);
    if (best) best->primaryLift=primary;
    return best;
}

} // namespace azurerender

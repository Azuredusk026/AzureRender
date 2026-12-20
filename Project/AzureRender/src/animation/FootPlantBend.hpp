#pragma once

#include "animation/FootPlant.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::foot_plant {

// Angles measure the change of direction at the knee. A straight leg has zero flexion.
struct BendLimits {
    float minimumDegrees = 8.F;
    float maximumCorrectionDegrees = 12.F;
    float correctionDegreesPerSecond = 300.F;
    float anticipationSeconds = 0.F;
    float swingPreviewSeconds = 0.F;
};

struct BendHistory {
    std::optional<Vector3> lastSole;
    Vector3 appliedOffset{};
    Vector3 soleFromAnchor{};
    float correction = 0;

    // A support gap can last a single simulation step. Finish releasing a
    // positive swing offset without asking a free leg to acquire a new lock.
    float releasedAngle(const BendLimits& limits, double dt) const {
        if (!(limits.swingPreviewSeconds>0 && dt>0 && dt<=.05 && correction>0)) return 0;
        // Give the same amount of time to lower the foot as it had to
        // anticipate a rise. The normal bend rate remains an upper bound.
        const float speed=std::min(limits.correctionDegreesPerSecond,
                                   limits.maximumCorrectionDegrees/limits.swingPreviewSeconds);
        return std::max(0.F,correction-speed*static_cast<float>(dt));
    }

    bool releaseSwing(const BendLimits& limits, double dt) const {
        return limits.swingPreviewSeconds>0 && dt>0 && dt<=.05 && correction>0;
    }
};

// Extrapolate the animated sole in the support frame. Backward motion
// during push-off must not raise the trailing foot over the next stair.
inline Vector3 swingDisplacement(const Vector3& current, const Vector3& previous,
                                 const Vector3& motion, const Vector3& platform,
                                 double dt, float horizon, float reach, bool descending = false) {
    using namespace internal;
    if (!(dt>0 && horizon>0 && reach>0)) return {};
    const Vector3 direction{motion[0]-platform[0],0,motion[2]-platform[2]};
    auto velocity=subtract(scaleVector(subtract(current,previous),1.F/static_cast<float>(dt)),platform);
    velocity[1]=0;
    const float speed=vectorLength(velocity);
    if (speed<.001F) return {};
    // While stepping down the rear sample may still see the higher
    // tread. A free leg follows its animated arc until real contact.
    // A loaded leg can still anticipate the short backward sweep.
    if (!descending && motion[1] < platform[1]-.05F) return {};
    if (descending) {
        // A loaded foot can move back relative to the body on descent.
        // Limit its sweep to the next two integration steps.
        horizon=std::min(horizon,2*static_cast<float>(dt));
    } else if (dot(velocity,direction)<=0) return {};
    return scaleVector(velocity,std::min(horizon,reach/speed));
}

struct BendRange {
    Vector3 hip;
    float upper, lower, animated, nearDistance, farDistance;

    static float degrees(float a, float b, float reach) {
        constexpr float toDegrees = 57.295779513F;
        return toDegrees * std::acos(std::clamp((reach*reach-a*a-b*b)/(2*a*b),-1.F,1.F));
    }

    static std::optional<BendRange> make(const Vector3& hip, const Vector3& knee, const Vector3& ankle,
                                          const BendLimits& limits, float previous, double elapsed) {
        using namespace internal;
        const float a=vectorLength(subtract(knee,hip)), b=vectorLength(subtract(ankle,knee));
        if (!(a>1e-5F && b>1e-5F)) return {};
        const float raw=degrees(a,b,vectorLength(subtract(ankle,hip)));
        const float step=limits.correctionDegreesPerSecond*static_cast<float>(elapsed);
        const float cap=limits.maximumCorrectionDegrees;
        const auto lengthAt=[&](float angle) {
            const float radians=std::clamp(angle,0.F,180.F)*.01745329252F;
            return std::sqrt(std::max(0.F,a*a+b*b+2*a*b*std::cos(radians)));
        };
        // Swing clearance may have lifted the leg past the stance cap. Return
        // at the same rate even when the previous floor suddenly disappears.
        const float low=std::max(limits.minimumDegrees,raw+std::max(previous-step,-cap));
        const float high=raw+std::clamp(previous+step,-cap,cap);
        if (high<low && previous-step<=cap) return {};
        return BendRange{hip,a,b,raw,lengthAt(std::max(high,low)),lengthAt(low)};
    }

    bool accepts(const Vector3& point) const {
        const auto length=internal::vectorLength(internal::subtract(point,hip));
        return length>=nearDistance-1e-5F && length<=farDistance+1e-5F;
    }

    Vector3 release(const Vector3& point) const {
        using namespace internal;
        const auto axis=subtract(point,hip);
        const float length=vectorLength(axis);
        if (length<=1e-5F) return point;
        return addVectors(hip,scaleVector(axis,std::clamp(length,nearDistance,farDistance)/length));
    }

    float applied(const Vector3& ankle) const {
        return degrees(upper,lower,internal::vectorLength(internal::subtract(ankle,hip)))-animated;
    }

    // When a toe leaves the edge of a stair, retain only the remaining lift.
    // Do not hold its horizontal position during the return to swing.
    float liftTo(const Vector3& ankle, const Vector3& up, float distance) const {
        using namespace internal;
        const auto axis=subtract(hip,ankle);
        const float height=dot(axis,up);
        const float squared=distance*distance-dot(axis,axis)+height*height;
        if (height<=0 || squared<=0) return 0;
        return std::max(0.F,height-std::sqrt(squared));
    }
    float remainingLift(const Vector3& ankle, const Vector3& up) const { return liftTo(ankle,up,farDistance); }
    float previewLift(const Vector3& ankle, const Vector3& up) const { return liftTo(ankle,up,nearDistance); }

    // The normal support cap constrains planting. A rising obstacle may demand
    // more flexion while the foot is free, before there is a contact to plant.
    float swingLift(const Vector3& ankle, const Vector3& up, float change) const {
        const float radians=std::clamp(animated+change,0.F,180.F)*.01745329252F;
        const float squared=upper*upper+lower*lower+2*upper*lower*std::cos(radians);
        return liftTo(ankle,up,std::sqrt(std::max(0.F,squared)));
    }
};

} // namespace azurerender::foot_plant

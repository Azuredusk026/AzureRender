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
};

struct BendHistory {
    Vector3 appliedOffset{};
    Vector3 soleFromAnchor{};
    float correction = 0;
};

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
};

} // namespace azurerender::foot_plant

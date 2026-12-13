#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>
#include <utility>

enum class CurveInterpolation { Step, Linear, CubicSpline };
struct AnimationCurve {
    std::vector<float> times, values;
    std::size_t width=0;
    CurveInterpolation interpolation=CurveInterpolation::Linear;
    bool rotation=false;
};
inline void validateCurve(const AnimationCurve& curve) {
    const auto stride=curve.interpolation==CurveInterpolation::CubicSpline?3U:1U;
    if(curve.times.empty()||!curve.width||curve.width>64||curve.values.size()!=curve.times.size()*curve.width*stride)
        throw std::invalid_argument("Animation curve output width or key count mismatch");
    if(curve.rotation&&curve.width!=4)throw std::invalid_argument("Quaternion curve requires four components");
    for(std::size_t i=0;i<curve.times.size();++i)
        if(!std::isfinite(curve.times[i])||curve.times[i]<0||(i&&curve.times[i]<=curve.times[i-1]))
            throw std::invalid_argument("Animation times must be finite, nonnegative and strictly increasing");
    for(float value:curve.values)if(!std::isfinite(value))throw std::invalid_argument("Animation output must be finite");
    if(curve.rotation)for(std::size_t key=0;key<curve.times.size();++key){
        float length=0;const auto offset=(key*stride+(stride==3?1:0))*4;
        for(unsigned i=0;i<4;++i)length+=curve.values[offset+i]*curve.values[offset+i];
        if(length<1e-16F)throw std::invalid_argument("Quaternion key must have nonzero length");
    }
}
// Owns validated input; mutable authoring curves keep the checked entry point.
class PreparedAnimationCurve {
public:
    explicit PreparedAnimationCurve(AnimationCurve curve):curve_(std::move(curve)){validateCurve(curve_);}
    std::vector<float> sample(float time) const {return interpolate(curve_,time);}
private:
    AnimationCurve curve_;
    friend std::vector<float> sampleCurve(const AnimationCurve&,float);
    static std::vector<float> interpolate(const AnimationCurve& curve,float time);
};
inline std::vector<float> sampleCurve(const AnimationCurve& curve,float time) {
    validateCurve(curve);
    return PreparedAnimationCurve::interpolate(curve,time);
}

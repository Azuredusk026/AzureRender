#pragma once
#include "render/LinearMath.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::atmosphere {
// A direction at infinity has zero homogeneous W. The translation column
// therefore cannot shift the flare relative to the physical disk.
struct SolarImage {
    float u{},v{},radiusPixels{},edgeWeight{};
};
inline SolarImage projectSolarImage(const internal::Matrix4& vp,const internal::Vector3& direction,
                                    float diskRadians,float width,float height){
    const auto project=[&](unsigned row){
        return vp[row]*direction[0]+vp[4+row]*direction[1]+vp[8+row]*direction[2];
    };
    const float depth=project(3);
    if(depth<=.001F || direction[1]<-diskRadians)return {};
    const float u=.5F+.5F*project(0)/depth,v=.5F+.5F*project(1)/depth;
    const float focal=.5F*height*std::hypot(vp[1],vp[5],vp[9]);
    const float radius=std::max(.75F,focal*std::tan(diskRadians)/depth);
    const float border=std::min(width*std::min(u,1.F-u),height*std::min(v,1.F-v));
    const float t=std::clamp((border+radius)/(2.F*radius),0.F,1.F);
    return {u,v,radius,t*t*(3.F-2.F*t)};
}
}

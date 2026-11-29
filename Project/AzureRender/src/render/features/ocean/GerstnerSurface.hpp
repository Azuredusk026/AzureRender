#pragma once
#include "scene/EnvironmentComponents.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace azurerender::ocean {
#include "../../../../shaders/features/ocean/gerstner_math.glsl"
using WaveTrain=std::array<GerstnerWave,6>;
inline WaveTrain makeGerstnerWaves(const OceanSurfaceComponent& s) {
    constexpr std::array<float,6> weights{.36F,.24F,.16F,.11F,.08F,.05F};
    constexpr std::array<float,6> directions{0.F,-17.F,24.F,-31.F,11.F,43.F};
    constexpr float tau=6.28318530718F;
    const unsigned count=std::clamp(s.swellCount,4u,6u);
    float total=0;
    for(unsigned i=0;i<count;++i)total+=weights[i];
    WaveTrain train{};
    for(unsigned i=0;i<count;++i){
        float fraction=float(i)/float(count-1);
        float wavelength=s.swellLongestMeters*std::pow(s.swellShortestMeters/s.swellLongestMeters,fraction);
        float angle=(s.windDirectionDegrees+directions[i])*tau/360.F;
        float amplitude=.5F*s.waveHeightMeters*s.swellStrength*weights[i]/total;
        float k=tau/wavelength;
        // Bound the combined horizontal derivative to keep the surface single-valued.
        float horizontal=std::min(amplitude*s.swellSteepness,.32F*weights[i]/(total*k));
        train[i]={std::cos(angle),std::sin(angle),k,std::sqrt(9.81F*k),amplitude,horizontal,2.399963F*i,0};
    }
    return train;
}
inline WaveSurface evaluateGerstnerSurface(const WaveTrain& train,float x,float z,float t) {
    WaveSurface value{0,0,0,1,0,0,0,0,1};
    for(const auto& wave:train)addGerstnerWave(wave,x,z,t,value);
    return value;
}
struct BuoyancySample {float height;std::array<float,3> normal;};
inline BuoyancySample sampleOceanHeightAndNormal(const WaveTrain& train,float waterLevel,float x,float z,float t) {
    float u=x,v=z;
    for(unsigned i=0;i<3;++i){
        auto point=evaluateGerstnerSurface(train,u,v,t);
        u=x-point.x;v=z-point.z;
    }
    auto point=evaluateGerstnerSurface(train,u,v,t);
    std::array<float,3> n{point.dyz*point.dzx-point.dzz*point.dyx,
                          point.dzz*point.dxx-point.dxz*point.dzx,
                          point.dxz*point.dyx-point.dyz*point.dxx};
    float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);for(float& axis:n)axis/=length;
    return {waterLevel+point.y,n};
}
}

#pragma once

#include "runtime/ComponentRegistry.hpp"
#include "scene/PlanarReflector.hpp"

namespace azurerender {
inline void registerPlanarReflector(ComponentRegistry& registry) {
    using Plane=scene::PlanarReflector;
    const auto field=[](const char* name,const char* label,auto member,double low,double high,
                        const char* unit="",unsigned precision=3) {
        return reflection::withEditor(reflection::property(name,label,member,low,high),unit,precision,true);
    };
    registry.registerRenderComponent<Plane>(reflection::reflectedType<Plane>(Plane::kTypeId,Plane::kVersion,{
        field("enabled","启用",&Plane::enabled,0,1,"",0),
        field("markedOnly","仅反射标记物体",&Plane::markedOnly,0,1,"",0),
        field("width","宽度",&Plane::width,.01,2000,"m"),
        field("height","高度",&Plane::height,.01,2000,"m"),
        field("resolutionScale","分辨率比例",&Plane::resolutionScale,.125,1),
        field("clipBias","裁剪偏移",&Plane::clipBias,0,1,"m"),
        field("receiverThickness","接收容差",&Plane::receiverThickness,.001,1,"m"),
        field("normalThreshold","法线余弦下限",&Plane::normalThreshold,.1,1),
        field("maxRoughness","最大粗糙度",&Plane::maxRoughness,.01,1),
        field("strength","反射权重",&Plane::strength,0,1),
        field("filterRadius","最大滤波半径",&Plane::filterRadius,0,12,"px"),
        field("maxDistance","反射距离",&Plane::maxDistance,.1,1000,"m")
    }));
    registry.setPresentation(Plane::kTypeId,{"平面反射","环境渲染"});
    using Source=scene::PlanarSource;
    registry.registerRenderComponent<Source>(reflection::reflectedType<Source>(Source::kTypeId,Source::kVersion,{
        field("enabled","参与镜面反射",&Source::enabled,0,1,"",0)
    }));
    registry.setPresentation(Source::kTypeId,{"镜面反射源","环境渲染"});
}
} // namespace azurerender

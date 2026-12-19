#pragma once

#include "runtime/ComponentRegistry.hpp"
#include "scene/IndirectLightComponents.hpp"

namespace azurerender {

inline void registerIndirectLightComponents(ComponentRegistry& registry) {
    const auto field=[](const char* name,const char* label,auto member,double low,double high,
                        const char* unit="",unsigned precision=3) {
        return reflection::withEditor(reflection::property(name,label,member,low,high),unit,precision,true);
    };
    using Grid=scene::IndirectLightGrid;
    registry.registerRenderComponent<Grid>(reflection::reflectedType<Grid>(Grid::kTypeId,Grid::kVersion,{
        field("enabled","启用",&Grid::enabled,0,1,"",0),
        field("spacing","探针间距",&Grid::spacing,.05,100,"m"),
        field("sizeX","横向探针数",&Grid::sizeX,2,64,"",0),
        field("sizeY","垂直探针数",&Grid::sizeY,2,64,"",0),
        field("sizeZ","纵向探针数",&Grid::sizeZ,2,64,"",0),
        field("bounces","漫反射次数",&Grid::bounces,1,3,"",0),
        field("intensity","间接光强度",&Grid::intensity,0,16),
        field("responseSeconds","响应时间",&Grid::responseSeconds,0,10,"s")
    }));
    registry.setPresentation(Grid::kTypeId,{"动态间接光网格","环境渲染"});
    using Patch=scene::DiffuseReflector;
    registry.registerRenderComponent<Patch>(reflection::reflectedType<Patch>(Patch::kTypeId,Patch::kVersion,{
        field("enabled","启用",&Patch::enabled,0,1,"",0),
        field("width","宽度",&Patch::width,.01,2000,"m"),
        field("height","高度",&Patch::height,.01,2000,"m"),
        field("albedo","漫反射率",&Patch::albedo,0,1),
        field("emission","线性自发光",&Patch::emission,0,65504)
    }));
    registry.setPresentation(Patch::kTypeId,{"漫反射面","环境渲染"});
    using Blocker=scene::IndirectLightBlocker;
    registry.registerRenderComponent<Blocker>(reflection::reflectedType<Blocker>(Blocker::kTypeId,Blocker::kVersion,{
        field("enabled","启用",&Blocker::enabled,0,1,"",0),
        field("offset","局部中心",&Blocker::offset,-10000,10000,"m"),
        field("radius","遮挡半径",&Blocker::radius,.01,100,"m"),
        field("opacity","遮挡强度",&Blocker::opacity,0,1)
    }));
    registry.setPresentation(Blocker::kTypeId,{"间接光遮挡体","环境渲染"});
}

} // namespace azurerender

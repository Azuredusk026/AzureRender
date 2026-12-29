#pragma once

#include "runtime/volume/Fields.hpp"
#include "render/features/ocean/OceanViewSettings.hpp"
namespace azurerender::volume {
inline void registerSurfaces(ComponentRegistry& registry) {
    using Face = FaceSdfSettings;
    define<Face>(registry, "面部阴影体积",
                 {property("enabled", "开启", &Face::enabled, 0, 1),
                  property("mirrorHorizontal", "水平翻转", &Face::mirrorHorizontal, 0, 1),
                  property("threshold", "阈值", &Face::threshold, 0, 1),
                  property("softness", "柔度", &Face::softness, .001, .5),
                  property("noseShadowStrength", "鼻影", &Face::noseShadowStrength, 0, 1),
                  property("jawShadowStrength", "下颌阴影", &Face::jawShadowStrength, 0, 1),
                  channel("shadowR", "阴影红", &Face::shadowColor, 0, 0, 1),
                  channel("shadowG", "阴影绿", &Face::shadowColor, 1, 0, 1),
                  channel("shadowB", "阴影蓝", &Face::shadowColor, 2, 0, 1),
                  channel("shadowA", "阴影权重", &Face::shadowColor, 3, 0, 1)},
                 &RenderSettings::faceSdf);
    using Ocean = OceanViewSettings;
    define<Ocean>(registry, "海面体积",
                  {property("foamScale", "白沫倍率", &Ocean::foamScale, 0, 4),
                   property("roughnessBias", "粗糙度偏移", &Ocean::roughnessBias, -1, 1),
                   property("reflectionScale", "天空反射倍率", &Ocean::reflectionScale, 0, 1)});
    using Layer = Layered2DSettings;
    define<Layer>(registry, "二维分层体积",
                  {property("view", "显示模式", &Layer::view, 0, 6), property("light", "光照", &Layer::light, 0, 2),
                   property("weather", "天气", &Layer::weather, 0, 2),
                   property("blur", "模糊", &Layer::blur, 0, 2)},
                  &RenderSettings::layered);
}

} // namespace azurerender::volume

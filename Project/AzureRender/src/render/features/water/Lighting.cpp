#include "render/features/water/Lighting.hpp"
#include "render/features/EnvironmentLighting.hpp"
#include "render/features/VolumeLighting.hpp"

namespace azurerender::water {
namespace {
LightBlock::Vec4 pack(const internal::Vector3& v, float w) { return {v[0],v[1],v[2],w}; }
}

Lighting Lighting::read(const RenderGraphBlackboard& board, const CameraViewDescriptor& camera,
                        const WaterMediumComponent& settings) {
    Lighting result{};
    auto& data = result.block;
    const auto* lights = board.find(volumeLighting);
    const auto* atmosphere = board.find(atmosphereLighting);
    const auto* cloud = board.find(cloudGroundShadow);
    const auto* sun = board.find(environmentSun);
    const auto* cascade = lights && lights->sun && settings.volumeShadows ? &*lights->sun : nullptr;
    const bool particles = settings.snowDensity > 0 && settings.snowBrightness > 0;
    const bool focus = settings.boundedByOcean && settings.causticStrength > 0;
    const auto* spot = lights && lights->spot && (settings.spotScatter > 0 || particles) ? &*lights->spot : nullptr;
    result.missingShadow = spot && settings.volumeShadows && !spot->atlas;
    if (result.missingShadow) spot = nullptr;
    if ((!focus && !particles && settings.sunScatter <= 0) || (sun && sun->direction[1] <= 0.F)) sun = nullptr;
    data.forward = pack(internal::normalize(internal::subtract(camera.target,camera.position)),
                        settings.fullResolution ? 1.F : 2.F);
    data.filters = {settings.sunAnisotropy,settings.spotAnisotropy,float(settings.lightSteps),0};
    if (sun) {
        const auto dir = internal::normalize(sun->direction);
        data.direction = pack(dir,settings.sunScatter);
        data.irradiance = pack(sun->irradiance,cloud ? cloud->spanMeters : 0.F);
        result.cloud = cloud;
        if (atmosphere) {
            result.air = &atmosphere->transmittance;
            data.planet[0] = atmosphere->planetRadiusAndHeight[0];
            data.planet[1] = atmosphere->planetRadiusAndHeight[1];
        }
        if (cascade && internal::dot(dir,internal::normalize(cascade->direction)) >= .9999F) {
            result.sun = &cascade->atlas;
            data.cascades = cascade->projections;
            data.splits = cascade->splits;
        }
    }
    if (spot) {
        data.positionRadius = spot->positionRadius;
        data.axis = spot->directionOuter;
        data.energy = spot->colorIntensity;
        data.cone = spot->cone;
        data.box = spot->box;
        data.boxParameters = spot->boxParameters;
        if (spot->atlas && settings.volumeShadows) {
            result.spot = &*spot->atlas;
            data.worldToUnit = spot->worldToUnit;
            data.tile = spot->tile;
            data.filters[3] = spot->bias;
        }
    }
    result.scatter = (settings.diagnostic == 0 || settings.diagnostic == 5) &&
                     ((sun && settings.sunScatter > 0) || (spot && settings.spotScatter > 0));
    return result;
}

void Lighting::bind(FeatureBindings& sets, unsigned slot, const FeatureImageBinding& fallback,
                    const FeatureImageBinding* flux, const FeatureSampler& point, const FeatureSampler& linear) const {
    auto depth = [&](unsigned index, const FeatureImageBinding* binding) {
        if (binding) sets.sampled(slot,index,*binding,point,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        else sets.sampled(slot,index,fallback,point);
    };
    sets.sampled(slot,3,flux ? *flux : fallback,linear);
    depth(4,spot);
    depth(5,sun);
    sets.sampled(slot,6,cloud ? *cloud : fallback,linear);
    sets.sampled(slot,7,air ? *air : fallback,point);
}

void Lighting::use(RenderGraph& graph, RenderGraph::PassId pass, const FeatureImageBinding* flux,
                   RenderGraphUsage usage) const {
    for (const auto* image : {spot,sun,cloud,air,flux})
        if (image) graph.use(pass,image->resource,usage,false);
}
} // namespace azurerender::water

#version 450
#extension GL_GOOGLE_include_directive : require
#include "fragment_sampling.glsl"
#include "sky_layers.glsl"
#include "sky_material_layers.glsl"
#include "sky_dome.glsl"
#include "sky_projection.glsl"
#include "sky_dome_fog.glsl"

layout(std140, binding = 0) uniform SkySurface {
    vec4 right, up, forward, color, parameters;
    SkyDetail detail;
    vec4 filterColor, stars, scatter, galaxyLow, galaxyMid, galaxyHigh;
    vec4 cloudFilter, sunFilter, shape, high;
    vec4 fog[5];
    vec4 distances, fogShape, variation, flare, oppositeFlare;
    vec4 skyDome, cloudDome, starTiles;
    vec4 skyOrigin, cloudOrigin;
} surface;
layout(binding = 1) uniform sampler2D starMap;
layout(binding = 2) uniform sampler2D galaxyMap;
layout(binding = 3) uniform sampler2D galaxyStarMap;
layout(binding = 4) uniform sampler2D galaxyVariationMap;
layout(binding = 5) uniform sampler2D lightScatteringMap;
layout(binding = 6) uniform sampler2D cloudTexture;
layout(binding = 7) uniform sampler2D cirrusCloudTexture;
layout(binding = 8) uniform sampler2D altocumulusCloudTexture;
layout(binding = 9) uniform sampler2D cirrostratusCloudTexture;
layout(binding = 10) uniform sampler2D chemtrailsTexture;
layout(binding = 11) uniform sampler2D fogVariationTexture;
layout(binding = 12) uniform sampler2D skyDomeUvOffsetMap;
layout(binding = 13) uniform sampler2D cloudDomeUvOffsetMap;
layout(location = 0) AZURE_SAMPLE in vec2 screenUv;
layout(location = 0) out vec4 outputColor;
layout(location = 1) out vec4 outputNormal;
layout(location = 2) out vec4 outputDisplayMask;

float highCloudMass(vec2 uv, float tier) {
    if (tier < .5 || !any(greaterThan(surface.high, vec4(0)))) return 0.;
    float cover = surface.high.x * texture(cirrusCloudTexture, uv).r
                + surface.high.y * texture(altocumulusCloudTexture, uv / surface.shape.w).r;
    if (tier > 1.5)
        cover += surface.high.z * texture(cirrostratusCloudTexture, uv).r
               + surface.high.w * texture(chemtrailsTexture, uv).r;
    return cover;
}

void main() {
    vec3 viewRay = surface.forward.xyz + (screenUv.x * 2. - 1.) * surface.right.xyz
                 + (1. - screenUv.y * 2.) * surface.up.xyz;
    vec3 ray = normalize(viewRay);
    float angle = surface.parameters.z;
    mat2 rotation = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
    ray.xz = rotation * ray.xz;
    SkyDetail d = surface.detail;
    bool dome = usesDome(surface.skyDome);
    bool cloudShell = usesDome(surface.cloudDome);
    int present = int(surface.galaxyHigh.a);
    vec2 disc = dome ? domeCoordinates(ray, surface.skyDome, surface.skyOrigin, rotation,
                                       skyDomeUvOffsetMap, (present & 2048) != 0) : skyDisc(ray);
    vec2 cloudUv = cloudShell ? domeCoordinates(ray, surface.cloudDome, surface.cloudOrigin, rotation,
                                                cloudDomeUvOffsetMap, (present & 4096) != 0) : skyDisc(ray);
    float altitude = ray.y - surface.up.w;
    vec2 ring = skyRing(ray, altitude);
    float footprint = max(length(dFdx(ray)), length(dFdy(ray))) / skyTau;
    float pole = 1. - smoothstep(.8, 1., abs(ray.y));
    float upper = smoothstep(-.02, .10, altitude);
    float tier = d.effects.w;
    float high = dome ? domeGradient(disc, surface.stars.w)
                      : pow(clamp(altitude, 0., 1.), surface.stars.w);
    DomeFilter grade = DomeFilter(surface.filterColor.rgb, surface.filterColor.w - 1., surface.scatter.a);
    vec3 color;
    if (dome) {
        vec3 gradient = mix(domeColor(d.horizon.rgb, grade), domeColor(d.zenith.rgb, grade), high);
        color = mix(domeColor(surface.color.rgb, grade), gradient, d.zenith.a);
        color += domeEmission(surface.scatter.rgb, grade) * texture(lightScatteringMap, disc).r;
        color += domeStars(starMap, galaxyMap, galaxyStarMap, galaxyVariationMap, disc, surface.starTiles,
                           surface.stars.rgb, surface.galaxyLow, surface.galaxyMid.rgb, surface.galaxyHigh.rgb,
                           tier, (present & 8) != 0);
    } else {
        color = mix(surface.color.rgb, mix(d.horizon.rgb, d.zenith.rgb, high), d.zenith.a);
        color += surface.scatter.rgb * (skyRingSample(lightScatteringMap, ring, 1., footprint, vec2(.5)) * pole);
        color = skyFilter(color, surface.filterColor, surface.scatter.a);
        color += mappedStars(starMap, galaxyMap, galaxyStarMap, galaxyVariationMap, disc, surface.stars.rgb,
                             surface.galaxyLow, surface.galaxyMid.rgb, surface.galaxyHigh.rgb, tier) * upper;
    }
    if (d.effects.x > 0.) color += skyAurora(ring, d, altitude) * upper * pole;
    if (cloudShell) {
        d.cloud.rgb = domeColor(d.cloud.rgb, grade);
        d.highCloud.rgb = domeColor(d.highCloud.rgb, grade);
        d.highlight.rgb = domeEmission(d.highlight.rgb, grade);
    }
    float highMass = highCloudMass(cloudUv, tier);
    color = mix(d.highCloud.rgb * surface.cloudFilter.rgb, color, exp(-highMass));
    vec3 sun = dot(d.incident.xyz, d.incident.xyz) > 1.e-8 ? -normalize(d.incident.xyz) : vec3(0., 1., 0.);
    if (cloudShell) {
        color = domeClouds(color, cloudUv, d, surface.cloudFilter, surface.sunFilter, surface.shape,
                           surface.galaxyMid.a, surface.parameters.w, dot(ray, sun));
    } else {
        float forward = pow(max(0., dot(ray, sun)), max(1., d.highlight.a));
        vec3 cloudy = mappedCumulus(cloudTexture, color, d, ring, altitude, footprint, surface.galaxyMid.a,
                                    surface.cloudFilter, surface.sunFilter, surface.shape, sun, forward,
                                    (present & 32) != 0);
        color = mix(color, cloudy, pole);
    }
    vec4 variation = surface.variation;
    if ((present & 1024) == 0 || tier < .5) variation.x = 0.;
    if (dome) {
        float range = length(viewRay) * surface.parameters.x;
        color = domeFog(fogVariationTexture, color, ray, range, altitude, sun, surface.distances,
                        surface.fog, surface.fogShape, variation, surface.flare,
                        surface.oppositeFlare, surface.sunFilter.rgb, grade);
    } else {
        float direct = skyFogPhase(ray - sun, surface.oppositeFlare.a, surface.variation.w);
        float opposite = skyFogPhase(ray + sun, surface.oppositeFlare.a, surface.variation.w);
        vec3 flare = surface.flare.a * (surface.flare.rgb * direct + surface.oppositeFlare.rgb * opposite)
                   * surface.sunFilter.rgb;
        color = mappedSkyFog(fogVariationTexture, color, ring, altitude, footprint, surface.distances, surface.fog,
                             surface.fogShape, variation.xyz, flare);
    }
    if (d.horizon.w > 0.) color = mix(color, skyCity(color, ring, d, altitude, footprint * skyTau), pole);
    if (d.particles.x > .5 && d.particles.y > 0.) color = skyPrecipitation(color, screenUv, d);
    outputColor = vec4(color * ((1. + d.tint.w) * surface.parameters.y), 1.);
    outputNormal = vec4(.5, .5, 1., 0.);
    outputDisplayMask = vec4(1, 0, 0, 1);
}

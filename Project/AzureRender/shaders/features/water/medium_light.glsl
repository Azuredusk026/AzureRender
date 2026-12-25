#include "volume_lighting.glsl"
#include "features/atmosphere/sampled_transmittance.glsl"
#include "caustic_chart.glsl"
layout(binding=3) uniform sampler2D fluxMap;
layout(binding=4) uniform sampler2D localDepth;
layout(binding=5) uniform sampler2D sunDepth;
layout(binding=6) uniform sampler2D cloudMap;
layout(binding=7) uniform sampler2D air;

float shadowTile(sampler2D depths,vec4 rect,vec3 p) {
    if (any(lessThan(p,vec3(0.))) || any(greaterThanEqual(p,vec3(1.)))) return 1.;
    ivec2 size = textureSize(depths,0);
    vec2 uv = (rect.xy+rect.zw*p.xy)*vec2(size)-.5;
    ivec2 low = ivec2(round(rect.xy*vec2(size)));
    ivec2 high = low + ivec2(round(rect.zw*vec2(size)))-1;
    ivec2 a = clamp(ivec2(floor(uv)),low,high);
    ivec2 b = clamp(ivec2(floor(uv))+1,low,high);
    vec4 q = step(vec4(p.z),vec4(texelFetch(depths,a,0).r,texelFetch(depths,ivec2(b.x,a.y),0).r,
                                texelFetch(depths,ivec2(a.x,b.y),0).r,texelFetch(depths,b,0).r));
    vec2 f = fract(uv);
    return mix(mix(q.x,q.y,f.x),mix(q.z,q.w,f.x),f.y);
}
float spotVisibility(vec3 p,vec3 toLight) {
    if (medium.light.tile.w<=0.) return 1.;
    vec4 h = medium.light.worldToUnit*vec4(p+toLight*medium.light.filters.w,1.);
    if (h.w<=0.) return 0.;
    return shadowTile(localDepth,medium.light.tile,h.xyz/h.w);
}
bool projectSun(vec3 p, out int c, out vec3 q) {
    if (medium.light.splits.x<=0.) return false;
    float z = dot(p-medium.eye.xyz,medium.light.forward.xyz);
    c = z<=medium.light.splits.x ? 0 : z<=medium.light.splits.y ? 1 : z<=medium.light.splits.z ? 2 : 3;
    if (z>medium.light.splits[c]) return false;
    vec4 h = medium.light.cascades[c]*vec4(p+.007*medium.light.direction.xyz,1.);
    q = h.xyz/h.w;
    q.xy = q.xy*.5+.5;
    return all(greaterThanEqual(q,vec3(0.))) && all(lessThan(q,vec3(1.)));
}
float solarVisibility(vec3 p) {
    int c;
    vec3 q;
    if (!projectSun(p,c,q)) return 1.;
    ivec2 size = textureSize(sunDepth,0)/2;
    ivec2 coord = ivec2(c&1,c>>1)*size+ivec2(q.xy*vec2(size));
    return step(q.z,texelFetch(sunDepth,coord,0).r);
}
float cloudVisibility(vec2 surface) {
    float span = medium.light.irradiance.a;
    if (span<=0.) return 1.;
    vec2 uv = (surface-floor(medium.eye.xz*(128./span))*(span/128.))/span;
    float weight = 1.-smoothstep(.43,.50,max(abs(uv.x),abs(uv.y)));
    return mix(1.,textureLod(cloudMap,clamp(uv+.5,0.,1.),0.).r,weight);
}

vec3 incidentSun() {
    vec3 energy = medium.light.irradiance.rgb;
    if (medium.light.planet.x > 0.)
        energy *= sampleSolarDisk(air,medium.light.planet.xy,medium.eye.w,medium.light.direction.y,.006);
    if (medium.grid.x>0.) energy *= 1.-dielectric(medium.light.direction.y,1./medium.scatter.w);
    return energy;
}

// Both maps are stored in the same sheared world coordinates. Interpolate
// the layers in depth and fade to neutral outside the reliable footprint.
float focusedFlux(vec3 point, float blur) {
    if (medium.caustic.x<=0.) return 1.;
    float depth = max(0.,medium.eye.w-point.y);
    vec2 delta = (point.xz+depth*meanSlope()-chartCentre())/chartSpan;
    float edge = max(abs(delta.x),abs(delta.y));
    vec4 samplePair = textureLod(fluxMap,delta+.5,0.);
    vec2 flux = mix(samplePair.rg,samplePair.ba,blur);
    if (blur<1.) {
        // Compare a focussed ray bundle to the surrounding diffuse footprint.
        // The four lobes use the prefiltered map, with no extra history.
        vec2 stepUV = 2.42/vec2(textureSize(fluxMap,0));
        vec2 centre = delta+.5;
        vec2 lo = textureLod(fluxMap,centre+stepUV,0.).ba
                + textureLod(fluxMap,centre-stepUV,0.).ba
                + textureLod(fluxMap,centre+vec2(stepUV.x,-stepUV.y),0.).ba
                + textureLod(fluxMap,centre+vec2(-stepUV.x,stepUV.y),0.).ba;
        vec2 resolved = 1.+.29*(flux-1.)+1.62*(flux-.25*lo);
        flux = mix(max(vec2(0.),resolved),flux,blur);
    }
    float t = depth/medium.caustic.y;
    float gain = mix(flux.x,flux.y,smoothstep(shallowPlane,1.,t));
    float weight = smoothstep(0.,.22,t)*(1.-smoothstep(1.25,2.25,t))*(1.-smoothstep(.29,.47,edge));
    return mix(1.,gain,weight);
}

float focusedFlux(vec3 point) {
    return focusedFlux(point,1.);
}

float spotPower(vec3 p, vec3 toLight, float d2) {
    float strength = localLightDistanceWeight(d2,medium.light.positionRadius.w,medium.light.cone.z,medium.light.cone.w);
    strength *= coneFalloff(-toLight,medium.light.axis,medium.light.cone.x);
    strength *= lightInfluenceBoxWeight(p,medium.light.box[0],medium.light.box[1],medium.light.box[2],medium.light.boxParameters);
    return strength*spotVisibility(p,toLight);
}

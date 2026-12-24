#include "features/ocean/gerstner_math.glsl"
#include "transport.glsl"

struct LightBlock {
    vec4 direction;       // to sun in air, energy multiplier
    vec4 irradiance;      // solar irradiance, cloud field span
    vec4 planet;
    vec4 forward;         // view depth axis, resolution divisor
    vec4 splits;
    mat4 cascades[4];
    vec4 positionRadius, axis, energy, cone;
    vec4 box[3], boxParameters;
    mat4 worldToUnit;
    vec4 tile;
    vec4 filters;         // g for sun and spot, samples, light-space bias (m)
};

layout(std430,binding=0) readonly buffer MediumParameters {
    mat4 invVP;
    GerstnerWave waves[6];
    vec4 eye;          // world position, mean surface elevation
    vec4 grid;         // cascades, clock, crest-height scale, orthographic
    vec4 lengths;
    vec4 absorption;   // sigma_a, far end of the integration interval
    vec4 scatter;      // sigma_s, index of refraction
    vec4 ambient;      // indirect light, diagnostic
    vec4 layer;        // falloff, reference Y
    vec4 region;       // centre, excess density
    vec4 radii;
    mat4 viewProjection;
    vec4 caustic;      // gain, second plane depth, spot scatter, particle gain
    vec4 particles;    // drift velocity, particles per cubic metre
    vec4 lens;         // glow, defocus radius, focal distance, vignette
    vec4 viewport;     // native resolution in pixels
    LightBlock light;
} medium;

vec3 atDepth(vec2 uv, float depth) {
    vec4 p = medium.invVP * vec4(uv*2.-1., depth, 1.);
    return p.xyz / max(p.w, 1e-8);
}
void viewRay(vec2 uv, out vec3 origin, out vec3 dir) {
    vec3 nearPoint = atDepth(uv,0.);
    if (medium.grid.w > .5) {
        dir = normalize(medium.invVP[2].xyz / medium.invVP[3].w);
        origin = nearPoint + dir * dot(medium.eye.xyz-nearPoint,dir);
    } else {
        origin = medium.eye.xyz;
        dir = normalize(nearPoint-origin);
    }
}
float opticalLength(vec3 origin, vec3 dir, float d) {
    return segmentMass(origin,dir,d,medium.layer.xy,medium.region,medium.radii.xyz);
}
vec3 transmission(float path) {
    return directTransmission(medium.absorption.rgb + medium.scatter.rgb,path);
}
vec3 indirectLight(vec3 origin, vec3 dir) {
    vec3 light = medium.ambient.rgb * extinctionWeight(medium.absorption.rgb, medium.scatter.rgb);
    return medium.grid.x>0. ? waterAmbient(light,medium.eye.w-origin.y,dir.y,
                                           medium.absorption.rgb+medium.scatter.rgb) : light;
}

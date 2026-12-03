#include "gerstner_math.glsl"
layout(std430,binding=4) readonly buffer SurfaceData {
    mat4 invViewProjection;
    GerstnerWave waves[6];
    vec4 optics,tint,scattering,subsurface,fog,cloud,lengths,wind,cloudProjection; // history flag, then ground-to-cloud XZ offset in metres
    mat4 cloudVP;
    vec2 planetRadiusAndHeight;
} water;
layout(push_constant) uniform Surface {mat4 vp;vec4 eye;vec4 levels;vec4 sun;vec4 light;} p;
float cascadeWeight(int layer,float distanceMeters){
    float start=layer==0?65.:(layer==1?300.:max(1500.,p.levels.w*.60));
    float end=layer==0?280.:(layer==1?1100.:max(4500.,p.levels.w*.98));
    return 1.-smoothstep(start,end,distanceMeters);
}

#include "gerstner_math.glsl"
#ifdef AZURE_OCEAN_LENS_SIDE
layout(std430,binding=2) readonly buffer SurfaceData {
#else
layout(std430,binding=4) readonly buffer SurfaceData {
#endif
    mat4 invViewProjection;
    GerstnerWave waves[6];
    vec4 optics,tint,scattering,subsurface,fog,cloud,lengths,wind,cloudProjection,foam; // history flag + cloud XZ offset; foam controls
    mat4 cloudVP;
    vec2 planetRadiusAndHeight;
    vec4 shore; // depth, foam strength, bottom visibility, swash period
    vec4 bed,firstBend,secondBend,shoreGrid;
#ifdef AZURE_OCEAN_INTERFACE
    vec4 extinctionAndIor,indirectAndRange,layer,region,radii;
#endif
} water;
layout(push_constant) uniform Surface {mat4 vp;vec4 eye;vec4 levels;vec4 sun;vec4 light;} p;
bool oceanOrthographicView(){
    // An affine world-to-clip matrix has constant homogeneous W.
    return all(equal(vec3(p.vp[0].w,p.vp[1].w,p.vp[2].w),vec3(0.)));
}
vec3 oceanParallelRay(){
    return normalize(water.invViewProjection[2].xyz/water.invViewProjection[3].w);
}
float cascadeWeight(int layer,float distanceMeters){
    float start=layer==0?65.:(layer==1?300.:max(1500.,p.levels.w*.60));
    float end=layer==0?280.:(layer==1?1100.:max(4500.,p.levels.w*.98));
    return 1.-smoothstep(start,end,distanceMeters);
}

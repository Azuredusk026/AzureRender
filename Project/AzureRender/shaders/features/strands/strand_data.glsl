// Per-instance static and animated buffers. Matches StrandGroom.hpp and StrandFrame.hpp.
struct Anchor { vec4 root; vec4 rest; vec4 normal; };
struct Chain { vec4 mid; vec4 tip; vec4 lastMid; vec4 lastTip; };
layout(std430, set=0, binding=1) readonly buffer Follicles { Anchor anchors[]; };
layout(std430, set=0, binding=4) readonly buffer Frame {
    mat4 vp, model, previous;
    vec4 eyeTime, viewport, sun, irradiance, rim, rimLight;
    vec4 size, tint, tip, scattering, wind, brush;
    uvec4 selection;
    vec4 simulation;
    vec4 world[9];
} p;

vec3 safeUnit(vec3 v) { return v * inversesqrt(max(1.e-12, dot(v, v))); }
vec3 inPlane(vec3 v, vec3 n) { return v - n * dot(n, v); }
vec3 aboveSkin(vec3 d, vec3 n, float minNormal) {
    return d + n * max(0., minNormal - dot(n, d));
}

#version 450
#extension GL_GOOGLE_include_directive : require
#include "granular_common.glsl"
layout(std430, binding = 2) readonly buffer Terrain { vec4 bed[]; };
layout(location = 0) out vec3 world;
layout(location = 1) out vec3 slope;

float displacement(vec2 xz) {
    float weight = envelope(xz);
    if (weight <= 0.) return 0.;
    vec2 uv = gridCoord(xz);
    ivec2 at = ivec2(uv);
    vec2 f = fract(uv);
    float a = mix(sampleCell(at).x, sampleCell(at + ivec2(1, 0)).x, f.x);
    float b = mix(sampleCell(at + ivec2(0, 1)).x, sampleCell(at + 1).x, f.x);
    // The motor stands on the undeformed bed. Keep sand in contact beneath
    // a loaded sole, revealing the stored depression as the shoe leaves.
    float d = mix(a, b, f.y) * weight;
    return d < 0. ? d * (1. - .92 * support(xz)) : d;
}

// Tensor Hermite interpolation with zero mixed derivative. The same knots
// and units as the physics mesh keep grounding independent of view detail.
vec4 terrain(vec2 xz) {
    vec2 uv = clamp((xz - scene.chart.xy) * scene.chart.z, vec2(0.), vec2(scene.chart.w - 1.));
    int n = int(scene.chart.w);
    ivec2 q = min(ivec2(uv), ivec2(n - 2));
    int i = q.x + q.y * n;
    vec4 a = bed[i], b = bed[i + 1], c = bed[i + n], d = bed[i + n + 1];
    vec2 t = uv - vec2(q);
    vec2 s = t * t * (3. - 2. * t);
    vec2 u = t * (t - 1.) * (t - 1.);
    vec2 v = t * t * (t - 1.);
    float hx = mix(a.y, c.y, s.y) * u.x + mix(b.y, d.y, s.y) * v.x;
    float hz = mix(a.z, b.z, s.x) * u.y + mix(c.z, d.z, s.x) * v.y;
    float height = mix(mix(a.x, b.x, s.x), mix(c.x, d.x, s.x), s.y) + (hx + hz) / scene.chart.z;
    vec3 gradients = mix(mix(a.yzw, b.yzw, t.x), mix(c.yzw, d.yzw, t.x), t.y);
    return vec4(height, gradients);
}

void main() {
    uint index = uint(gl_VertexIndex);
    ivec2 cell = ivec2(index & scene.lattice.y, index >> scene.lattice.x) - ivec2(scene.lattice.z);
    cell += scene.tileOrigins[gl_InstanceIndex] * int(scene.lattice.w);
    vec2 xz = pc.window.xy + vec2(cell) / float(scene.lattice.w);
    vec4 base = terrain(xz);
    world = vec3(xz.x, base.x + displacement(xz), xz.y);
    slope = base.yzw;
    gl_Position = pc.viewProjection * vec4(world, 1.);
}

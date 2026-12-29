#version 450
#extension GL_GOOGLE_include_directive : require
#include "granular_slope.glsl"

struct Source { vec4 origin; vec4 motion; };
layout(std430, binding = 0) readonly buffer View {
    mat4 worldToClip;
    vec4 right, up, chart, sun;
    Source events[];
} stream;
layout(std430, binding = 2) readonly buffer Terrain { vec4 bed[]; };
layout(location = 0) out vec2 quad;
layout(location = 1) out vec4 particle;

vec3 bedSample(vec2 xz) {
    vec4 chart = stream.chart;
    vec2 p = clamp((xz - chart.xy) * chart.z, vec2(0.), vec2(chart.w - 1.));
    int size = int(chart.w);
    ivec2 q = min(ivec2(p), ivec2(size - 2));
    int i = q.y * size + q.x;
    vec2 f = p - vec2(q);
    return mix(mix(bed[i].xyz, bed[i+1].xyz, f.x), mix(bed[i+size].xyz, bed[i+size+1].xyz, f.x), f.y);
}

vec4 random4(float seed) {
    vec4 p = fract(seed * vec4(.1031, .103, .0973, .1099));
    p += dot(p, p.wzxy + 33.33);
    return fract((p.xxyz + p.yzzw) * p.zywx);
}

void main() {
    const vec2 corners[] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1),
                                  vec2(-1,1), vec2(1,-1), vec2(1,1));
    int id = gl_VertexIndex / 6;
    Source source = stream.events[id / 32];
    int local = id % 32;
    vec4 r = random4(source.motion.w + float(local) * 37.137);
    float t = source.origin.z;
    float energy = source.motion.z;
    float lateral = source.origin.w;
    vec2 fore = source.motion.xy;
    vec2 across = vec2(-fore.y, fore.x) * (local % 2 == 0 ? -1. : 1.);
    vec2 radial = normalize(across * (.2 + r.z) + fore * (r.y * 2. - 1.));
    vec2 outward = mix(radial, across, lateral);
    vec2 origin = source.origin.xy + outward * (.066 + .136 * lateral);
    vec2 drift = (outward * (.45 + 1.18 * r.w) - fore * (.35 + .74 * lateral)) * energy;

    bool dust = local < 6;
    float age = t / (.49 + .33 * r.x);
    float dragTime = (1. - exp(-3.2 * t)) * .3125;
    vec2 p = origin + drift * dragTime + vec2(.23, -.12) * (t * t);
    vec3 base = bedSample(origin);
    vec3 slope = normalize(vec3(-base.y, 1., -base.z));
    float tone = slopeTone(slopeLight(slope, stream.sun.xyz));
    float y = base.x + .038;
    float size, opacity;
    if (dust) {
        y += (.23 + r.z * .74) * energy * dragTime;
        size = (.068 + .243 * age) * (.55 + r.w) * sqrt(energy);
        opacity = .185 * smoothstep(0., .08, age) * (1. - smoothstep(.14, 1., age)) * energy;
    } else {
        y += t * ((.78 + 1.57 * r.x) * sqrt(energy) - 4.905 * t);
        size = .002 + .006 * r.y;
        opacity = .86 * (1. - smoothstep(.13, .46, t));
    }
    quad = corners[gl_VertexIndex % 6];
    vec3 pos = vec3(p.x, y, p.y) + size * (stream.right.xyz * quad.x + stream.up.xyz * quad.y);
    gl_Position = stream.worldToClip * vec4(pos, 1.);
    // Fine grains rise into the light. The diffuse cloud stays near the
    // original bed tone, including when the slope turns away from the sun.
    float lift = dust ? .09 + .12 * r.z : .42;
    particle = vec4(opacity, (dust ? 1.03 : 1.46) + .27 * r.z, stream.right.w, mix(tone, 1., lift));
}

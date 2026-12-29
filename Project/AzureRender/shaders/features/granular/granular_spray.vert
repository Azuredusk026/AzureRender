#version 450
#extension GL_GOOGLE_include_directive : require
#include "granular_slope.glsl"

#include "granular_air.glsl"
layout(location = 0) out vec2 quad;
layout(location = 1) out vec4 particle;

void main() {
    const vec2 corners[] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1),
                                  vec2(-1,1), vec2(1,-1), vec2(1,1));
    int id = gl_VertexIndex / 6;
    Source source = stream.events[id / 32];
    int local = id % 32;
    vec4 r = random4(source.motion.w + float(local) * 37.137);
    float t = source.origin.z;
    float energy = source.motion.z;
    float edge = source.origin.w;
    bool shoe = edge != 0. && edge != 1.;
    float lateral = edge == 0. ? 0. : 1.;
    vec2 fore = source.motion.xy;
    float side = shoe ? sign(edge) : (local % 2 == 0 ? -1. : 1.);
    vec2 across = vec2(-fore.y, fore.x) * side;
    vec2 radial = normalize(across * (.2 + r.z) + fore * (r.y * 2. - 1.));
    vec2 outward = mix(radial, across, lateral);
    vec2 origin = source.origin.xy + outward * (.066 + .136 * lateral);
    vec2 drift = (outward * (.45 + 1.18 * r.w) - fore * (.35 + .74 * lateral)) * energy;
    if (shoe) {
        origin = source.origin.xy + across * abs(edge) * (.47 + .56 * r.x) + fore * (.12 * r.y - .075);
        drift = (across * (.47 + 1.46 * r.w) - fore * (.18 + 1.7 * r.z)) * energy;
    }

    bool dust = local < 6;
    float age = t / (.49 + .33 * r.x);
    float dragTime = (1. - exp(-3.2 * t)) * .3125;
    vec2 wind = stream.wind.w > 0. ? stream.wind.xy * stream.wind.z : vec2(0.);
    vec2 p = origin + drift * dragTime + wind * (.078 * t * t);
    vec3 base = bedSample(origin);
    vec3 slope = normalize(vec3(-base.y, 1., -base.z));
    float tone = slopeTone(slopeLight(slope, stream.sun.xyz));
    float y = base.x + .038;
    float size, opacity;
    if (dust) {
        y += (.23 + r.z * .74) * energy * dragTime;
        size = (.068 + .243 * age) * (.55 + r.w) * sqrt(energy);
        opacity = (shoe ? .28 : .185) * smoothstep(0., .08, age) * (1. - smoothstep(.14, 1., age)) * energy;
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

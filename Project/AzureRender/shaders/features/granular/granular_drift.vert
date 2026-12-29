#version 450
#extension GL_GOOGLE_include_directive : require
#include "granular_air.glsl"
#include "granular_noise.glsl"
#include "granular_slope.glsl"

layout(location = 0) out vec2 quad;
layout(location = 1) out vec3 detail;
layout(location = 2) flat out vec4 mist;

// Place each corner in a wind-aligned ellipsoid. In the unit sphere's
// space a view-normal section is a disc, even when looking along the wind.
vec3 section(mat3 axes, vec3 radii, vec3 eye, vec2 q, out float thickness) {
    vec3 ray = (eye * axes) / radii;
    thickness = 1. / max(.001, length(ray));
    vec3 n = ray * thickness;
    vec3 axis = abs(n.x) < .93 ? vec3(1,0,0) : vec3(0,1,0);
    vec3 v = normalize(cross(n, axis));
    return radii * (q.x * cross(v, n) + q.y * v);
}

void main() {
    int cells = int(stream.domain.x), groups = int(stream.domain.y);
    int id = gl_VertexIndex / 6;
    int tile = id / (2 * groups);
    int group = id / 2 % groups;
    bool fine = (id & 1) == 1;
    vec2 wind = stream.wind.xy, across = vec2(-wind.y, wind.x);
    mat2 basis = mat2(wind, across);
    float t = stream.eyeTime.w;
    vec2 travel = vec2(t * stream.wind.z, 0.);
    const vec2 spacing = vec2(9., 6.4);
    vec2 eye = stream.eyeTime.xz * basis;
    vec2 cell = floor((eye - travel) / spacing) + vec2(tile % cells, tile / cells) - float(cells / 2);
    float seed = hash(cell) * 1069. + 3.7;
    vec4 r = random4(seed);
    vec2 center = (cell + .15 + .70 * r.xy) * spacing + travel;
    float distanceToEye = length(eye - center);
    if (distanceToEye > 49.) {
        gl_Position = vec4(2., 2., 0., 1.);
        return;
    }

    // Each station sheds a low streak and a lighter puff. Both share a
    // rolling gust and move independently of the camera and actor.
    vec4 jitter = random4(seed + float(id % (2 * groups)) * 17.531);
    float x = ((float(group) + jitter.x) / float(groups)) * 2. - 1.;
    float phase = .84 * t + 31. * r.z;
    float wave = .63 * sin(phase + 4.3 * x) + .37 * sin(9. * x - .78 * t + r.w * 15.);
    float sweep = .58 * wave + .33 * sin(.38 * t + 21. * r.y + x * 2.);
    float offset = (1.3 + .65 * r.w) * (jitter.y - .5) + sweep;
    float along = (3.3 + 3.1 * r.w) * x + .29 * sin(phase + jitter.w * 9.);
    vec2 xz = basis * (center + vec2(along, offset));
    vec3 bed = bedSample(xz);
    float lift = (.14 + .33 * jitter.w) * (.95 + .48 * wave);
    vec3 p = vec3(xz.x, bed.x + (fine ? .46 : 1.) * lift, xz.y);

    vec3 view = stream.eyeTime.xyz - p;
    float range = length(view);
    if (range <= 1.7) {
        gl_Position = vec4(2., 2., 0., 1.);
        return;
    }
    vec3 normal = normalize(vec3(-bed.y, 1., -bed.z));
    vec3 tangent = normalize(vec3(wind.x, dot(bed.yz, wind), wind.y));
    mat3 axes = mat3(tangent, cross(normal, tangent), normal);
    vec3 radii = fine ? vec3(2.24, .54, .195) : vec3(1.91, 1.21, .61);
    radii *= vec3(.75 + .63 * jitter.z, .72 + .54 * jitter.x, .73 + .76 * jitter.w);
    const vec2 corners[] = vec2[](vec2(-1,-1), vec2(1,-1), vec2(-1,1),
                                  vec2(-1,1), vec2(1,-1), vec2(1,1));
    quad = corners[gl_VertexIndex % 6];
    float thickness;
    vec3 local = section(axes, radii, view / range, quad, thickness);
    gl_Position = stream.worldToClip * vec4(p + axes * local, 1.);
    detail = vec3(local.x + 27. * jitter.y - .69 * t, local.y + 15. * r.x, local.z + 5. * r.w - .13 * t);

    float fade = smoothstep(2.3, 5., range) * (1. - smoothstep(32., 49., distanceToEye));
    float gust = smoothstep(.05, .73, .46 + .33 * sin(.63 * t + r.z * 47.) + .42 * (r.w - .5));
    float energy = mix(.09, 1., gust) * (.95 - .56 * x * x) * (fine ? 1.2 : .94);
    float light = slopeTone(slopeLight(normal, stream.sun.xyz));
    mist = vec4(fade * energy, stream.right.w, light, thickness);
}

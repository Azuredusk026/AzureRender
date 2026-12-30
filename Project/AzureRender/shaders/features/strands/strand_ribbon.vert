#version 450
#extension GL_GOOGLE_include_directive : require
#include "strand_data.glsl"

struct Root { vec4 position; uvec4 packed; vec4 clump; };
layout(std430, set=0, binding=0) readonly buffer Groom { Root roots[]; };
layout(std430, set=0, binding=3) readonly buffer Motion { Chain chains[]; };
layout(location=0) out vec3 color;
layout(location=1) noperspective out vec4 footprint;

// Diffuse projection of the selected panorama, in the same longitude
// convention as the sky and mesh reflection. Cost is independent of map size.
vec3 strandWorld(vec3 n) {
    if (p.world[0].w < .5)
        return mix(vec3(.24, .155, .146), vec3(.305, .372, .57), n.y * .5 + .5);
    float c = p.world[1].w, s = p.world[2].w;
    n.xz = mat2(c,s,-s,c) * n.xz;
    vec3 incident = p.world[0].rgb + p.world[1].rgb*n.x + p.world[2].rgb*n.y + p.world[3].rgb*n.z
        + p.world[4].rgb*n.x*n.y + p.world[5].rgb*n.y*n.z + p.world[6].rgb*n.z*n.x
        + p.world[7].rgb*(n.x*n.x-n.z*n.z) + p.world[8].rgb*(3.*n.y*n.y-1.);
    return max(incident, vec3(0.));
}

vec3 decode(uint packed) {
    vec2 o = unpackSnorm2x16(packed);
    vec3 n = vec3(o, 1. - abs(o.x) - abs(o.y));
    n.xy += mix(vec2(1.), vec2(-1.), greaterThanEqual(n.xy, vec2(0.))) * max(0., -n.z);
    return normalize(n);
}

vec3 offset(uint index) {
    Anchor a = anchors[index];
    return chains[index].tip.xyz - .5 * (safeUnit(mix(a.rest.xyz, a.normal.xyz, .36)) + a.rest.xyz);
}

// RGB absorption and azimuth are approximations. Opposite longitudinal shifts
// separate the white cuticle reflection and the broader tinted internal return.
vec3 fiber(vec3 c, vec3 n, vec3 tangent, vec3 eye, vec3 light, vec3 power, float t, float grain) {
    float l = dot(n, light);
    float wrap = clamp((l + .42) * .704, 0., 1.);
    float u = dot(tangent, light);
    float cylinder = sqrt(max(0., 1. - u * u));
    vec3 diffuse = c * (.8 + .2 * cylinder) * wrap;
    if (p.selection.z == 3u) return power * diffuse;
    vec3 halfDirection = safeUnit(eye + light);
    float h = dot(tangent, halfDirection);
    float shift = .058 + .054 * (grain - .5);
    float sigma = .04 + .22 * p.scattering.z;
    vec2 axis = (h + vec2(-shift, 1.66 * shift)) / (sigma * vec2(1., 1.68));
    vec2 peak = exp2(-.72 * axis * axis);
    float grazing = 1. - clamp(dot(eye, n), 0., 1.);
    vec3 reflection = .158 * vec3(1., .97, .92) * peak.x + .32 * sqrt(c) * peak.y;
    reflection *= p.scattering.x * (wrap + .12) * (.31 + .69 * t) * (.64 + .56 * grazing);
    float back = max(0., -dot(eye, light));
    vec3 transmission = sqrt(c) * p.scattering.y * (.15 + .85 * back * back)
                      * (grazing * grazing + .09) * (.42 + .58 * t) * (.3 + .7 * cylinder);
    return power * (diffuse + reflection + transmission);
}

void main() {
    uint id = uint(gl_InstanceIndex);
    bool guides = p.selection.z == 1u;
    float t = float(gl_VertexIndex >> 1) / float(p.selection.y);
    float side = (gl_VertexIndex & 1) == 0 ? -1. : 1.;
    Root root;
    vec3 n, comb;
    float amount;
    if (guides) {
        Anchor a = anchors[id];
        root.position = a.root;
        n = a.normal.xyz;
        comb = a.rest.xyz;
        amount = 1.;
    } else {
        root = roots[id];
        n = decode(root.packed.x);
        comb = decode(root.packed.y);
        amount = min(1., root.position.w * 12.);
    }
    vec3 center = (p.model * vec4(root.position.xyz, 1.)).xyz;
    mat3 basis = mat3(p.model);
    vec3 worldNormal = safeUnit(transpose(inverse(basis)) * n);
    vec3 eye = safeUnit(p.eyeTime.xyz - center);
    vec4 origin = p.vp * vec4(center, 1.);
    float extent = root.position.w * p.size.x;
    float facing = dot(worldNormal, eye);
    float modelScale = length(basis * n);
    float padding = extent * modelScale * p.viewport.w * 2. / p.viewport.y;
    if (facing < -.23 || origin.w + padding <= 0. ||
        any(greaterThan(abs(origin.xy), vec2(origin.w + padding + .01)))) {
        gl_Position = vec4(2., 2., 2., 1.);
        footprint = vec4(0.); color = vec3(0.); return;
    }

    float grain = .5;
    vec3 pigment = vec3(1.);
    vec3 mid, tip;
    if (guides) {
        mid = chains[id].mid.xyz;
        tip = chains[id].tip.xyz;
    } else {
        uvec2 pair = uvec2(root.packed.w & 65535u, root.packed.w >> 16u);
        vec4 paint = unpackUnorm4x8(root.packed.z);
        grain = paint.a;
        pigment = paint.rgb * paint.rgb;
        vec3 bend = mix(offset(pair.x), offset(pair.y), root.clump.w);
        // Short undercoat resists wind. Limit agglomeration to a fraction of the local shaft.
        vec3 tuft = root.clump.xyz / max(.001, extent);
        tuft *= min(1., .69 * inversesqrt(max(.001, dot(tuft, tuft))));
        float bundle = p.size.z * (1. - grain * .51);
        vec3 direction = comb + .64 * bend * root.position.w;
        mid = .5 * safeUnit(aboveSkin(mix(direction, n, .33), n, .15));
        vec3 terminal = comb + 1.43 * bend * root.position.w + 1.8 * bundle * tuft;
        tip = mid + .5 * safeUnit(aboveSkin(terminal, n, .04));
    }
    // Quadratic interpolation passes through the two simulated points and the fixed root.
    vec3 curvature = 2. * tip - 4. * mid;
    vec3 straight = tip - curvature;
    vec3 delta = basis * (extent * (straight + curvature * t) * t);
    vec3 tangent = safeUnit(basis * (straight + 2. * t * curvature));
    vec4 clip = origin + p.vp * vec4(delta, 0.);
    vec4 dt = p.vp * vec4(tangent, 0.);
    vec2 projected = (dt.xy * clip.w - dt.w * clip.xy) * p.viewport.xy;
    vec2 axis = vec2(-projected.y, projected.x);
    axis *= inversesqrt(max(dot(axis, axis), 1.e-12));
    float taper = (1. - .89 * t * t) * (1. - smoothstep(.89, 1.01, t));
    float width = p.size.y * (.78 + .43 * grain) * taper * modelScale;
    float radius = .5 * width * p.viewport.w / max(.005, clip.w);
    if (guides) radius = max(.66, 1.48 * taper);
    float span = radius + .52;
    clip.xy += (2. * side * span) * clip.w * axis / p.viewport.xy;
    gl_Position = clip;
    float swipe = dot(origin.xy / max(origin.w, .001), vec2(.39, -.11)) + .5;
    float reveal = clamp((p.tint.w * 1.035 - swipe) * 30., 0., 1.);
    float alpha = (guides ? .98 : .91) * amount * reveal * smoothstep(-.23, .14, facing);
    // Smoothly suppress the far side of a tuft before it crosses the silhouette.
    // Only the color estimate is depth-biased. Coverage remains multiplicative.
    float depth = (p.simulation.z - clip.w) * p.simulation.w;
    float front = .16 + smoothstep(-.11, .48, facing);
    float weight = (.14 + 2.2 * t * t) * front * exp2(clamp(depth, -10., 4.));
    footprint = vec4(side * span, radius, alpha, weight);
    vec3 base = pigment * p.tint.rgb * mix(vec3(1.), p.tip.rgb, t * t);
    base *= mix(.81, 1.19, grain);
    float cavity = mix(p.size.w, 1., smoothstep(.0, .94, t));
    if (guides) color = mix(vec3(.15, .45, 1.45), vec3(2.2, 1.25, .36), t);
    else if (p.selection.z == 2u) color = base;
    else if (p.selection.z == 4u) color = .5 + .5 * tangent;
    else {
        vec3 sky = strandWorld(worldNormal);
        vec3 key = fiber(base, worldNormal, tangent, eye, p.sun.xyz, p.irradiance.xyz, t, grain);
        vec3 edge = fiber(base, worldNormal, tangent, eye, p.rim.xyz, p.rimLight.xyz, t, grain);
        color = (base * sky + key + edge) * cavity;
    }
}

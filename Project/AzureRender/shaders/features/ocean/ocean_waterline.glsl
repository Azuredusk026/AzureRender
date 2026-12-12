// Shared contact field. X is the submerged distance weight and Y the
// incident pressure. Z fades the displacement near grazing silhouettes.
layout(rg32f, binding=6) uniform readonly image2D opaqueDepth;

vec3 opaqueHit(ivec2 pixel, float depth) {
    vec2 ndc = (vec2(pixel) + .5) / water.wind.zw * 2. - 1.;
    vec4 hit = water.invViewProjection * vec4(ndc, depth, 1.);
    return hit.xyz / max(hit.w, 1e-7);
}

// Neighbours determine the solid's orientation only. Coverage always
// comes from the signed depth at this pixel, including at silhouettes.
vec3 waterline(ivec2 pixel, float surfaceDepth, vec3 position, vec3 V,
               vec2 domain, float heightNorm, float compression) {
    float depth = imageLoad(opaqueDepth, pixel).r;
    if (depth >= 1. || depth <= surfaceDepth) return vec3(0.);
    vec3 hit = opaqueHit(pixel, depth);
    vec3 delta = position - hit;
    float gap = length(delta);
    if (delta.y <= 0. || gap >= .35) return vec3(0.);
    float edge = exp(-5.5 * gap) * (1. - smoothstep(.25, .35, gap));
    ivec2 last = imageSize(opaqueDepth) - 1;
    ivec2 x = min(pixel + ivec2(1, 0), last);
    ivec2 y = min(pixel + ivec2(0, 1), last);
    vec3 a = opaqueHit(x, imageLoad(opaqueDepth, x).r) - hit;
    vec3 b = opaqueHit(y, imageLoad(opaqueDepth, y).r) - hit;
    vec3 face = cross(a, b);
    face *= sign(dot(face, V)) * inversesqrt(max(dot(face, face), 1e-20));
    float facing = smoothstep(-.76, .46, -dot(face.xz, water.wind.xy));
    // Deep-water dispersion for the local incident wave packet.
    float k = 2. * 3.14159265 / clamp(water.optics.z, .65, 2.6);
    float phase = dot(domain, water.wind.xy) * k - water.optics.w * sqrt(9.81 * k);
    float runup = smoothstep(-.58, .72, sin(phase) + .55 * heightNorm + .34 * compression);
    float stable = smoothstep(.12, .57, dot(face, V));
    stable *= 1. - smoothstep(.0025, .0225, max(dot(a, a), dot(b, b)));
    return vec3(edge, facing * (.28 + .72 * runup), stable);
}

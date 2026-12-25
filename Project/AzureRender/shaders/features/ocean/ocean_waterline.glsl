// Shared contact field. X is the submerged distance weight and Y the
// approach speed offshore or run-up weight on the shore. Z fades the
// shoreline displacement near grazing silhouettes.
layout(rg32f, binding=6) uniform readonly image2D opaqueDepth;

vec3 opaqueHit(ivec2 pixel, float depth) {
    vec2 ndc = (vec2(pixel) + .5) / water.wind.zw * 2. - 1.;
    vec4 hit = water.invViewProjection * vec4(ndc, depth, 1.);
    return hit.xyz / max(hit.w, 1e-7);
}

#ifdef OCEAN_SHORE_SAMPLE
// The vertical shoaling limit is independent of the camera-ray contact gap.
struct ShoreSample {
    float depth;
    float bed;
    float packedColor;
    float opaqueGap;
};
#endif

// Neighbours determine the solid's orientation only. Coverage always
// comes from the signed depth at this pixel, including at silhouettes.
vec3 waterline(ivec2 pixel, float surfaceDepth, vec3 position, vec3 V,
               vec2 domain, float heightNorm, float compression
#ifdef OCEAN_SHORE_SAMPLE
               , vec2 orbitalVelocity, out ShoreSample shore
#endif
) {
#ifdef OCEAN_SHORE_SAMPLE
    vec2 center = imageLoad(opaqueDepth, pixel).rg;
    shore = ShoreSample(0., 0., center.g, 1.);
    float depth = center.r;
#else
    float depth = imageLoad(opaqueDepth, pixel).r;
#endif
    if (depth >= 1. || depth <= surfaceDepth) return vec3(0.);
    vec3 hit = opaqueHit(pixel, depth);
    vec3 delta = position - hit;
    float gap = length(delta);
#ifdef OCEAN_SHORE_SAMPLE
    shore.opaqueGap = gap;
    // A grazing ray can miss contact and still see a shallow bed.
    float probeDepth = water.shore.x * (water.bed.w > 0. ? 2.6 : 1.);
    bool shallow = water.shore.x > 0. && delta.y < probeDepth;
    if (delta.y <= 0. || (gap >= .35 && !shallow)) return vec3(0.);
    // On a graded shore the bed is known, even on glancing rays. Only
    // neighbouring solids in the contact zone need a face normal.
    if (shallow && water.bed.w > 0.) {
        vec2 plane = hit.xz * shoreAxes(water.bed.xy) - vec2(water.bed.z, 0.);
        float bedY = p.eye.w + water.bed.w * shoreDistance(plane, water.firstBend.xyz, water.secondBend.xyz);
        shore.depth = delta.y;
        shore.bed = 1. - smoothstep(.026, .14, hit.y - bedY);
        if (gap >= .35) return vec3(0.);
    }
#else
    if (delta.y <= 0. || gap >= .35) return vec3(0.);
#endif
    float edge = exp(-5.5 * gap) * (1. - smoothstep(.25, .35, gap));
    ivec2 last = imageSize(opaqueDepth) - 1;
    ivec2 x = min(pixel + ivec2(1, 0), last);
    ivec2 y = min(pixel + ivec2(0, 1), last);
    vec3 a = opaqueHit(x, imageLoad(opaqueDepth, x).r) - hit;
    vec3 b = opaqueHit(y, imageLoad(opaqueDepth, y).r) - hit;
    vec3 face = cross(a, b);
#ifdef OCEAN_SHORE_SAMPLE
    float invLength = inversesqrt(max(dot(face, face), 1e-20));
    if (shallow && water.bed.w <= 0.) {
        float up = abs(face.y) * invLength;
        shore.depth = delta.y;
        shore.bed = smoothstep(.72, .96, up) * (1. - smoothstep(.12, .44, max(length(a), length(b))));
    }
    if (gap >= .35) return vec3(0.);
    face *= sign(dot(face, V)) * invLength;
#else
    face *= sign(dot(face, V)) * inversesqrt(max(dot(face, face), 1e-20));
#endif
    float stable = smoothstep(.12, .57, dot(face, V));
    stable *= 1. - smoothstep(.0025, .0225, max(dot(a, a), dot(b, b)));
#ifdef OCEAN_SHORE_SAMPLE
    if (water.shore.x<=0.) {
        // Fade discontinuous silhouettes and use normal separation so the
        // contact footprint does not inflate at oblique viewing angles.
        float separation = max(.35*gap,abs(dot(face,delta)));
        float footprint = (1.-smoothstep(.015,.195,separation))*(1.-smoothstep(.24,.35,gap));
        float approach = -dot(face.xz,orbitalVelocity);
        return vec3(footprint*stable,approach,0.);
    }
#endif
    float facing = smoothstep(-.76, .46, -dot(face.xz, water.wind.xy));
    // Deep-water dispersion for the local incident wave packet.
    float k = 2. * 3.14159265 / clamp(water.optics.z, .65, 2.6);
    float phase = dot(domain, water.wind.xy) * k - water.optics.w * sqrt(9.81 * k);
    float runup = smoothstep(-.58, .72, sin(phase) + .55 * heightNorm + .34 * compression);
    if (water.bed.w > 0.)
        runup = smoothstep(-.02, .38, heightNorm + .58 * compression);
    return vec3(edge, facing * (.28 + .72 * runup), stable);
}

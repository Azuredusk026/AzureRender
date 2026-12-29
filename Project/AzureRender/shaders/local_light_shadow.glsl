// Polar axes are ordered +X, -X, +Y, -Y, +Z, -Z. Ties use the same
// dominant axis for both depth projection and atlas addressing.
vec3 pointFaceVector(vec3 v, out int face) {
    vec3 a = abs(v);
    if (a.x >= a.y && a.x >= a.z) {
        face = v.x >= 0.0 ? 0 : 1;
        return vec3(face == 0 ? -v.z : v.z, v.y, a.x);
    }
    if (a.y >= a.z) {
        face = v.y >= 0.0 ? 2 : 3;
        return vec3(v.x, face == 2 ? -v.z : v.z, a.y);
    }
    face = v.z >= 0.0 ? 4 : 5;
    return vec3(face == 4 ? v.x : -v.x, v.y, a.z);
}

// Compare depth per tap and keep the footprint inside its own face. The
// raster projection includes the PCF guard at shared edges and corners.
float localShadowPcf(texture2D depth, sampler sharedSampler, ObjectShadowRecord record,
                     vec3 position, vec3 normal) {
    vec3 toSource = record.receiverSampling.xyz - position;
    float distanceSquared = dot(toSource, toSource);
    float range = record.receiverSampling.w;
    if (range == 0.0 || distanceSquared < 1.e-10) return 1.0;
    vec3 l = toSource * inversesqrt(distanceSquared);
    float cosine = dot(l, normal);
    vec3 offset = l * record.biasAndFilter.y
                + normal * sign(cosine) * (1.0 - abs(cosine)) * record.biasAndFilter.x;
    ivec2 size = textureSize(sampler2D(depth, sharedSampler), 0);
    ivec2 origin = ivec2(round(record.atlasRect.xy * vec2(size)));
    ivec2 extent = ivec2(round(record.atlasRect.zw * vec2(size)));
    vec3 receiver = position + offset;
    if (range < 0.0) {
        if (distanceSquared >= range * range) return 1.0;
        int face;
        receiver = pointFaceVector(offset - toSource, face);
        extent = ivec2(extent.x / 3);
        origin += ivec2(face % 3, face / 3) * extent;
    }
    vec4 p = record.worldToUnit * vec4(receiver, 1);
    if (p.w <= 0.0) return 1.0;
    vec3 q = p.xyz / p.w;
    if (any(lessThan(q, vec3(0))) || any(greaterThan(q, vec3(1)))) return 1.0;
    vec2 pixel = q.xy * vec2(extent);
    if (all(equal(record.biasAndFilter.zw, vec2(0)))) {
        ivec2 tap = origin + clamp(ivec2(floor(pixel)), ivec2(1), extent - 2);
        return step(q.z - 1.0 / 65535.0, texelFetch(sampler2D(depth, sharedSampler), tap, 0).r);
    }
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 tap = ivec2(floor(pixel + vec2(x, y) * record.biasAndFilter.zw));
            tap = origin + clamp(tap, ivec2(1), extent - 2);
            lit += step(q.z - 1.0 / 65535.0, texelFetch(sampler2D(depth, sharedSampler), tap, 0).r);
        }
    }
    return lit / 9.0;
}

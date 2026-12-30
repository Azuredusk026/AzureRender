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

// Depth is affine on a projected plane. For a unit-depth ray d(u,v) and
// plane dot(n,p)=h, depth is A + B*dot(n,d)/h. Compare at the sampled
// texel centre, rather than using one depth across a sloped receiver.
// No screen derivatives are needed inside a divergent light loop.
vec2 localReceiverSlope(mat4 projection, vec3 normal, float plane, float intercept, ivec2 extent) {
    mat3 rows = transpose(mat3(projection));
    vec3 forward = vec3(projection[0].w, projection[1].w, projection[2].w);
    vec3 right = rows[0] - .5 * forward;
    vec3 up = rows[1] - .5 * forward;
    vec2 axis = vec2(dot(right, right), dot(up, up));
    if (abs(plane) <= 1.e-7 || min(axis.x, axis.y) <= 1.e-10) return vec2(0);
    vec2 slope = vec2(dot(normal, right), dot(normal, up)) / (axis * vec2(extent));
    return slope * (intercept / plane);
}

float localReceiverCompare(texture2D depth, sampler sharedSampler, ivec2 tap, ivec2 origin,
                           vec3 receiver, vec2 slope) {
    vec2 delta = vec2(tap) + .5 - receiver.xy;
    // A smoothed vertex normal can cross a silhouette. Never move the
    // receiver farther away than its biased centre or behind the near plane.
    float z = max(0., receiver.z + min(0., dot(delta, slope)));
    return step(z - 1. / 65535., texelFetch(sampler2D(depth, sharedSampler), origin + tap, 0).r);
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
    vec3 planeNormal = normal;
    float intercept;
    if (range < 0.0) {
        if (distanceSquared >= range * range) return 1.0;
        int face;
        receiver = pointFaceVector(offset - toSource, face);
        if (face < 2) planeNormal = vec3(face == 0 ? -normal.z : normal.z, normal.y, 0.);
        else if (face < 4) planeNormal = vec3(normal.x, face == 2 ? -normal.z : normal.z, 0.);
        else planeNormal = vec3(face == 4 ? normal.x : -normal.x, normal.y, 0.);
        intercept = record.worldToUnit[3].z;
        extent = ivec2(extent.x / 3);
        origin += ivec2(face % 3, face / 3) * extent;
    } else {
        intercept = (record.worldToUnit * vec4(record.receiverSampling.xyz, 1.)).z;
    }
    vec4 p = record.worldToUnit * vec4(receiver, 1);
    if (p.w <= 0.0) return 1.0;
    vec3 q = p.xyz / p.w;
    if (any(lessThan(q, vec3(0))) || any(greaterThan(q, vec3(1)))) return 1.0;
    vec2 pixel = q.xy * vec2(extent);
    float plane = dot(offset - toSource, normal);
    vec2 slope = localReceiverSlope(record.worldToUnit, planeNormal, plane, intercept, extent);
    vec3 projected = vec3(pixel, q.z);
    if (all(equal(record.biasAndFilter.zw, vec2(0)))) {
        ivec2 tap = clamp(ivec2(floor(pixel)), ivec2(1), extent - 2);
        return localReceiverCompare(depth, sharedSampler, tap, origin, projected, slope);
    }
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 tap = ivec2(floor(pixel + vec2(x, y) * record.biasAndFilter.zw));
            tap = clamp(tap, ivec2(1), extent - 2);
            lit += localReceiverCompare(depth, sharedSampler, tap, origin, projected, slope);
        }
    }
    return lit / 9.0;
}

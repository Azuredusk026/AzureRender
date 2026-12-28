// Optional details on version-two lit character materials. The host validates
// classes, input ranges and feature masks before assigning the two rows.
// Inputs and outputs are scene-linear. No screen position, object or time key.
vec3 azureAngelRing(vec4 p, vec3 tint, vec3 baseNormal, vec3 mapped, vec3 strand,
                    vec3 cameraUp, vec3 view, vec3 light, vec3 halfDir,
                    vec3 incident, float visibility) {
    // Normal elevation gives the halo its silhouette-following curve. Keep
    // most of the low frequency geometry, then split it with the mapped normal.
    vec3 n = normalize(mix(baseNormal, mapped, .34));
    float height = dot(n, cameraUp) - p.z;
    float spread = min(.55, .58 * fwidth(height));
    float width = sqrt(p.y * p.y + spread * spread);
    float band = exp2(-2.25 * height * height / (width * width)) * (p.y / width);
    // Project the strand back into the perturbed tangent frame. The anisotropic
    // lobe is brightest when the strand is perpendicular to the half vector.
    vec3 v = strand - n * dot(n, strand);
    vec3 axis = v * inversesqrt(max(1.e-6, dot(v, v)));
    float tilt = dot(cameraUp, halfDir) - p.z * dot(n, halfDir);
    float halfShift = dot(axis, halfDir) - .64 * dot(cameraUp, axis) * tilt;
    float roughness = .045 + .4 * p.y + .32 * (1. - p.w);
    float strandWidth = length(vec2(roughness, min(.55, .6 * fwidth(halfShift))));
    float specular = exp2(-1.6 * halfShift * halfShift / (strandWidth * strandWidth));
    specular *= roughness / strandWidth;
    float facing = smoothstep(.06, .5, dot(n, view));
    float wrap = smoothstep(-.38, .65, dot(n, light));
    float mask = band * mix(1., specular, p.w) * facing * wrap;
    return tint * incident * (p.x * mask * mix(.12, 1., visibility));
}

// Widen the terminator in normal space. Let the shadow map darken the same
// band without applying the occlusion twice. This modifies diffuse energy
// only, preserving the independently lit specular, emissive and rim channels.
vec3 azureSoftShadow(vec4 p, vec3 tint, vec3 normal, vec3 light, float visibility) {
    float d = dot(normal, light) - p.z;
    float width = length(vec2(p.y, min(.5, .65 * fwidth(d))));
    float lit = smoothstep(-width, width, d);
    float blocker = p.w * (1. - smoothstep(.01, .99, visibility));
    return mix(vec3(1.), tint, p.x * (1. - lit * (1. - blocker)));
}

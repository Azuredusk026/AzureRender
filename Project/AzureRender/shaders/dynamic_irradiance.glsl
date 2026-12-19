#ifndef AZURE_DYNAMIC_IRRADIANCE_GLSL
#define AZURE_DYNAMIC_IRRADIANCE_GLSL

// The static clipmap or SH grid occupies the prefix of the same frame-local
// storage buffer. The last two rows describe the additional world-space field.
vec3 sampleDynamicIrradiance(vec3 position, vec3 normal) {
    int end = irradianceCells.length();
    vec4 origin = irradianceCells[end - 2];
    vec4 grid = irradianceCells[end - 1];
    vec3 at = (position - origin.xyz) / origin.w;
    vec3 margins = min(at, grid.xyz - 1.0 - at);
    float coverage = min(margins.x, min(margins.y, margins.z));
    if (coverage <= 0.0) return vec3(0);
    ivec3 dimensions = ivec3(grid.xyz);
    ivec3 base = min(ivec3(floor(at)), dimensions - 2);
    vec3 fraction = at - vec3(base);
    int start = end - 2 - 3 * dimensions.x * dimensions.y * dimensions.z;
    vec3 incident = vec3(0);
    vec4 basis = vec4(normal, 1.0);
    for (int i = 0; i < 8; ++i) {
        ivec3 corner = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        ivec3 p = base + corner;
        int cell = start + 3 * (p.x + dimensions.x * (p.y + p.z * dimensions.y));
        vec3 weight = mix(1.0 - fraction, fraction, vec3(corner));
        incident += weight.x * weight.y * weight.z *
            vec3(dot(irradianceCells[cell], basis), dot(irradianceCells[cell + 1], basis),
                 dot(irradianceCells[cell + 2], basis));
    }
    return max(incident, vec3(0)) * (grid.w * smoothstep(0.0, 0.5, coverage));
}
#endif

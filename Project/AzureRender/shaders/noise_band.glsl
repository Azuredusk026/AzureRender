#ifndef AZURE_NOISE_BAND_GLSL
#define AZURE_NOISE_BAND_GLSL

// Tile-local seeds for the two independent cellular and interpolated fields.
// Derive the second component without consuming an image or a sampler.
uvec2 azureBandSeed(ivec2 cell) {
    uint row = uint(cell.y) ^ 0x41c64e6du;
    uint mixed = row * (row + uint(cell.x));
    uint column = (mixed ^ (mixed >> 5u)) * 0x27d4eb2du;
    return uvec2(row ^ (column << 3u), column) >> 8u;
}

vec3 azureBandPhase(vec3 speeds, float time) {
    return sin(speeds * time);
}

float azureBandCellDistance(vec2 position, float angle, bool trigonometric) {
    vec2 origin = floor(position);
    vec2 current = position - origin;
    float minimumSquared = 2.0;
    for (int row = -1; row <= 1; ++row) {
        for (int column = -1; column <= 1; ++column) {
            vec2 offset = vec2(column, row);
            vec2 cell = origin + offset;
            vec2 seed;
            if (trigonometric) {
                seed = fract(sin(vec2(dot(cell, vec2(47.63, 89.98)), dot(cell, vec2(15.27, 99.41)))));
            } else {
                seed = vec2(azureBandSeed(ivec2(cell))) * (1.0 / 16777216.0);
            }
            vec2 point = 0.5 + 0.5 * vec2(sin(angle * seed.x), cos(angle * seed.y));
            vec2 delta = offset - current + point;
            minimumSquared = min(minimumSquared, dot(delta, delta));
        }
    }
    return sqrt(minimumSquared);
}

// Displace in world space so instances with different rotations stay in phase.
vec3 azureBandDisplacement(vec3 position, vec4 shape, vec4 motion, float seconds) {
    vec3 phase = azureBandPhase(motion.xyz, shape.z * seconds + shape.w);
    vec2 domain = position.xz * vec2(1.0, motion.w);
    float angle = phase.y + 10.0;
    float horizontal = azureBandCellDistance((domain + vec2(phase.x, 0.0)) * shape.y, angle, true);
    float vertical = azureBandCellDistance((domain + vec2(0.0, phase.z)) * shape.y, angle, false);
    vec3 displacement = shape.x * (2.0 * vec3(horizontal, vertical, vertical) - 1.0);
    displacement.z *= motion.w;
    return displacement;
}

float azureBandValue(vec2 position) {
    ivec2 cell = ivec2(floor(position));
    vec2 fraction = fract(position);
    vec2 weight = fraction * fraction * (3.0 - 2.0 * fraction);
    float lower = mix(float(azureBandSeed(cell).y), float(azureBandSeed(cell + ivec2(1, 0)).y), weight.x);
    float upper = mix(float(azureBandSeed(cell + ivec2(0, 1)).y),
                      float(azureBandSeed(cell + ivec2(1, 1)).y), weight.x);
    return mix(lower, upper, weight.y) * (1.0 / 16777216.0);
}

float azureBandOctaves(vec2 domain) {
    return 0.5 * azureBandValue(domain) + 0.25 * azureBandValue(2.0 * domain)
         + 0.125 * azureBandValue(4.0 * domain);
}

// The lower edge rises to the peak. The upper ramp determines the color falloff.
// Output remains straight RGBA for the normal unlit composition path.
vec4 azureSampleNoiseBand(vec3 position, float time, vec4 shape, vec4 lower, vec3 upper, vec4 motion) {
    vec2 domain = position.xz * vec2(1.0, motion.w) + azureBandPhase(motion.xyz, time).xz;
    vec2 scaled = domain * lower.w;
    float density = azureBandOctaves(scaled * 0.25) * azureBandOctaves(scaled * 0.1);
    float middle = shape.x + shape.z * (shape.y - shape.x);
    float rise = smoothstep(shape.x, middle, position.y);
    float fall = 1.0 - smoothstep(middle, shape.y, position.y);
    float envelope = rise * rise * fall * fall;
    float edge = clamp(envelope + density - 1.0, 0.0, 1.0);
    float alpha = mix(edge, density * envelope, shape.w);
    return vec4(mix(upper, lower.xyz, fall * fall), alpha);
}
#endif

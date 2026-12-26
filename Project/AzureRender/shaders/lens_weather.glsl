#ifndef AZURE_LENS_WEATHER_GLSL
#define AZURE_LENS_WEATHER_GLSL

float lensNoise(vec2 point) {
    vec3 v = fract(point.xyx * vec3(.1031, .11369, .13787));
    v += dot(v, v.yzx + 19.19);
    return fract((v.x + v.y) * v.z);
}

// One moving bead per cell. XY carries refraction, Z carries glints.
vec3 lensDroplet(vec2 coord, float time) {
    vec2 grid = coord * vec2(36, 16);
    grid.y += lensNoise(vec2(floor(grid.x), 3.5)) - time * 0.38;
    float seed = lensNoise(floor(grid));
    vec2 offset = fract(grid) - vec2(0.24 + 0.52 * seed, 0.5);
    offset.y *= 2.25;
    float radius = 0.06 + 0.129 * seed;
    float d = length(offset) / radius;
    float alpha = (1.0 - smoothstep(0.68, 1.0, d)) * smoothstep(0.25, 0.62, seed);
    vec2 normal = offset / radius;
    float glint = 1.0 - smoothstep(0.05, 0.42, length(normal + vec2(0.3,0.45)));
    return vec3(normal * 0.010, 0.6 * glint + 0.06 * d) * alpha;
}

float lensStreaks(vec2 coord, float time) {
    vec2 grid = vec2(coord.x + coord.y * 0.16, coord.y - time) * vec2(155.0, 6.0);
    float seed = lensNoise(floor(grid));
    vec2 delta = abs(fract(grid) - vec2(0.24 + seed * 0.52, 0.5));
    return smoothstep(0.66, 1.0, seed) * (1.0 - smoothstep(0.0, 0.19, delta.x))
           * (1.0 - smoothstep(0.0, 0.43, delta.y));
}

vec2 lensWeather(vec2 uv, vec2 aspect, float t, vec2 amount, out vec3 scatter) {
    vec2 coord = uv * aspect;
    vec2 refractUv = uv;
    scatter = vec3(0);
    if (amount.x > 0.0) {
        vec3 bead = lensDroplet(coord, t);
        refractUv += bead.xy * amount.x / aspect;
        float rain = lensStreaks(coord, t * 1.42) * 0.14 + lensStreaks(coord * 1.61, t * 1.19) * 0.065;
        scatter += vec3(0.58,0.78,1.0) * (rain + bead.z) * amount.x;
    }
    if (amount.y > 0.0) {
        vec2 wave = vec2(sin(coord.y * 56.0 - t * 2.45 + sin(coord.x * 11.0)),
                         sin(coord.y * 109.0 + t * 1.42 + coord.x * 8.0));
        refractUv += wave * vec2(0.004,0.0018) * smoothstep(0.15, 1.0, uv.y) * amount.y;
    }
    return refractUv;
}

#endif

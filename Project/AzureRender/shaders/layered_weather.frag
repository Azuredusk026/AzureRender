#version 450
#extension GL_GOOGLE_include_directive : require
#include "lens_weather.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
layout(binding = 0) uniform sampler2D radiance;
layout(push_constant) uniform Weather {
    vec4 lens;   // time, aspect, light origin
    vec4 amount; // rain, ripples, shafts, bokeh
    vec4 drift;  // camera offset
} p;

vec3 motes(vec2 coord, float t, float depth) {
    vec2 grid = (coord + p.drift.xy * depth + vec2(t * 0.012, t * 0.018)) * (7.0 / depth);
    float seed = lensNoise(floor(grid));
    vec2 delta = fract(grid) - 0.5 + 0.17 * sin(seed * vec2(72,83) + t * vec2(0.27,0.21));
    float r = length(delta) / (0.04 + seed * seed * 0.14);
    float shape = (1.0 - smoothstep(0.72, 1.15, r)) * (0.52 + 0.48 * smoothstep(0.65, 0.8, r));
    float glow = smoothstep(0.57, 0.98, seed) * (0.55 + 0.45 * sin(seed * 79.0 + t * 0.9));
    return mix(vec3(0.28,0.47,0.92), vec3(1.0,0.55,0.19), seed) * shape * glow;
}

void main() {
    float t = p.lens.x;
    vec2 aspect = vec2(p.lens.y, 1.0);
    vec2 coord = uv * aspect;
    vec3 scatter;
    vec2 refractUv = lensWeather(uv, aspect, t, p.amount.xy, scatter);
    vec4 plate = texture(radiance, refractUv);
    if (p.amount.z > 0.0) {
        vec2 delta = coord - p.lens.zw * aspect;
        float ray = delta.x / max(delta.y + 0.36, 0.05);
        float fan = exp(-abs(ray) * 1.65) * smoothstep(-0.31, 0.24, delta.y);
        float bands = 0.58 + 0.23 * sin(ray * 22.0 + t * 0.2) + 0.19 * sin(ray * 67.0 - t * 0.27);
        // Integrate bright window gaps along each ray. Dark silhouettes occlude
        // the shaft locally, and the accumulation is stable under camera motion.
        vec3 incident = vec3(0);
        for (int i = 0; i < 8; ++i) {
            float s = (float(i) + 0.5) * 0.125;
            vec2 at = mix(refractUv, p.lens.zw, s);
            vec3 energy = textureLod(radiance, at, 0).rgb;
            incident += clamp(energy - 0.12, 0.0, 2.0) * (1.0 - s * 0.52);
        }
        float receiver = mix(0.2, 1.0, smoothstep(0.015, 0.19, dot(plate.rgb, vec3(0.21,0.72,0.07))));
        scatter += (vec3(0.15,0.117,0.075) + incident * 0.105) * fan * bands * p.amount.z * receiver;
    }
    if (p.amount.w > 0.0)
        scatter += (motes(coord, t, 0.52) + motes(coord, t, 1.13)) * p.amount.w;
    result = vec4(plate.rgb + scatter, plate.a);
}

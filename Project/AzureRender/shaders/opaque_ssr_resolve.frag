#version 450

#include "material_output_precision.glsl"

layout(location = 0) in vec2 screenUv;

layout(binding = 0) uniform sampler2D opaqueSceneColor;
layout(binding = 1) uniform sampler2D snapshotDepth;
layout(binding = 2) uniform sampler2D singlePassNormal;
layout(binding = 3) uniform sampler2D singlePassSsrResponse;
layout(binding = 4) uniform sampler2D singlePassSsrAmbient;
layout(rgba32f, binding = 5) uniform readonly image2D computedScreenReflection;

layout(push_constant) uniform ResolveParameters {
    uint ssrEnabled;
} resolve;

layout(location = 0) out vec4 outputColor;
layout(location = 1) out vec4 outputNormal;
layout(location = 2) out vec4 outputDisplayMask;

vec4 sampleComputedScreenReflection(vec2 uv) {
    ivec2 size = imageSize(computedScreenReflection);
    vec2 pixel = uv * vec2(size) - 0.5;
    ivec2 first = ivec2(floor(pixel));
    vec2 f = fract(pixel);
    vec4 taps[4];
    for (int tap = 0; tap < 4; ++tap) {
        taps[tap] = imageLoad(
            computedScreenReflection,
            clamp(first + ivec2(tap % 2, tap / 2), ivec2(0), size - 1));
    }
    return mix(mix(taps[0], taps[1], f.x), mix(taps[2], taps[3], f.x), f.y);
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(snapshotDepth, pixel, 0).r;
    if (depth >= 1.0) {
        discard;
    }
    gl_FragDepth = depth;
    vec3 beauty = texelFetch(opaqueSceneColor, pixel, 0).rgb;
    if (resolve.ssrEnabled != 0u) {
        vec4 response = texelFetch(singlePassSsrResponse, pixel, 0);
        if (response.a > 0.5) {
            vec4 ambient = texelFetch(singlePassSsrAmbient, pixel, 0);
            vec2 uv = gl_FragCoord.xy / vec2(textureSize(opaqueSceneColor, 0));
            vec4 refl = sampleComputedScreenReflection(uv);
            beauty += refl.a * (response.rgb * refl.rgb - ambient.rgb);
            if (ambient.a > 0.5) {
                beauty = azureMaterialOutputPrecision(vec4(beauty, 1.0), true).rgb;
            }
        }
    }
    outputColor = vec4(beauty, 1.0);
    outputNormal = texelFetch(singlePassNormal, pixel, 0);
    outputDisplayMask = vec4(1.0, 0.0, 0.0, 0.0);
}

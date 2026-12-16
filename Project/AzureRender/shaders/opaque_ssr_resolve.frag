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

#include "reflection_bilinear.glsl"

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(snapshotDepth, pixel, 0).r;
    if (depth >= 1.0) {
        discard;
    }
    gl_FragDepth = depth;
    vec3 beauty = texelFetch(opaqueSceneColor, pixel, 0).rgb;
    vec4 response = texelFetch(singlePassSsrResponse, pixel, 0);
    uint flags = uint(response.a);
    // Leave color and hardware depth untouched until the original material
    // samples the completed snapshot. Coplanar non-rim winners keep depth.
    if ((flags & 4u) != 0u) discard;
    if (resolve.ssrEnabled != 0u) {
        if ((flags & 1u) != 0u) {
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
    outputDisplayMask = vec4((flags & 2u) == 0u ? 1.0 : 0.0, 0.0, 0.0, 0.0);
}

#version 450
#extension GL_GOOGLE_include_directive : require
#include "lens_weather.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
layout(binding = 0) uniform sampler2D radiance;
layout(binding = 1) uniform sampler2D sceneDepth;
layout(push_constant) uniform Lens {
    float rain, ripple, seconds, radius;
    float focus, range, nearPlane, farPlane;
    uint planar, orthographic;
} p;

// 正向 Z。近远比写法避免远端的两个大数相减，也避免近远平面相乘。
float eyeDistance(float z) {
    if (z >= 1.0) return p.farPlane;
    if (p.orthographic != 0u) return mix(p.nearPlane, p.farPlane, z);
    return p.nearPlane / ((1.0 - z) + z * (p.nearPlane / p.farPlane));
}

// 将米制容差映射为设备深度差。两侧采用较窄的远侧界限。
float deviceTolerance(float distanceToEye) {
    float span = min(0.04 * distanceToEye, 0.25 * p.range);
    if (p.orthographic != 0u) return span / (p.farPlane - p.nearPlane);
    return (p.nearPlane / distanceToEye) * (span / (distanceToEye + span))
           / (1.0 - p.nearPlane / p.farPlane);
}

// 颜色为双线性采样。四个参与插值的像素都必须位于中心深度附近。
float coverage(vec2 at, float z, float limit) {
    if (p.planar != 0u) return 1.0;
    vec4 delta = abs(textureGather(sceneDepth, at) - z);
    float worst = max(max(delta.x, delta.y), max(delta.z, delta.w));
    return 1.0 - smoothstep(0.25 * limit, limit, worst);
}

// 每个点旋转四次，六组半径平方均匀覆盖圆盘面积。采样位置与帧号和时间无关。
const vec2 disk[6] = vec2[](
    vec2(0.480631, 0.137819), vec2(0.253201, 0.828184),
    vec2(0.050128, 0.284290), vec2(0.480651, 0.593555),
    vec2(0.177923, 0.620492), vec2(0.928987, 0.231623));

vec3 defocus(ivec2 pixel, vec2 size) {
    vec3 center = texelFetch(radiance, pixel, 0).rgb;
    float radius = p.radius;
    float z = 0.0, limit = 1.0;
    if (p.planar == 0u) {
        z = clamp(texelFetch(sceneDepth, pixel, 0).r, 0.0, 1.0);
        float distanceToEye = eyeDistance(z);
        // 对焦带宽为 range 米，带外再用一个带宽平滑过渡至最大半径。
        radius *= smoothstep(0.5, 1.5, abs(distanceToEye - p.focus) / p.range);
        limit = max(deviceTolerance(distanceToEye), 1e-7);
    }
    if (radius <= 0.5) return center;

    vec2 texel = 1.0 / size;
    vec4 sum = vec4(center, 1.0);
    float middle = smoothstep(2.0, 3.5, radius);
    float outer = smoothstep(5.0, 7.0, radius);
    for (int i = 0; i < 6; ++i) {
        float strength = i < 2 ? 1.0 : (i < 4 ? middle : outer);
        if (strength == 0.0) break;
        vec2 tap = disk[i] * radius;
        for (int turn = 0; turn < 4; ++turn) {
            vec2 at = uv + tap * texel;
            float weight = strength * coverage(at, z, limit);
            sum += vec4(textureLod(radiance, at, 0.0).rgb, 1.0) * weight;
            tap = vec2(-tap.y, tap.x);
        }
    }
    return mix(center, sum.rgb / sum.a, smoothstep(0.5, 1.25, radius));
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 size = vec2(textureSize(radiance, 0));
    vec3 color;
    if (p.radius > 0.0) {
        color = defocus(pixel, size);
    } else if (p.rain > 0.0 || p.ripple > 0.0) {
        vec3 scatter;
        vec2 at = lensWeather(uv, vec2(size.x / size.y, 1.0), p.seconds, vec2(p.rain, p.ripple), scatter);
        color = textureLod(radiance, at, 0.0).rgb + scatter;
    } else {
        color = texelFetch(radiance, pixel, 0).rgb;
    }
    // 全屏 HDR 合成覆盖目标，避免预乘混合叠回原图或上一帧的临时图。
    result = vec4(color, 1.0);
}

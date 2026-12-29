#version 450
#extension GL_GOOGLE_include_directive : require
#include "granular_noise.glsl"
layout(binding = 1) uniform sampler2D sceneDepth;
layout(push_constant) uniform Light { vec4 light, shade; } pc;
layout(location = 0) in vec2 quad;
layout(location = 1) in vec3 detail;
layout(location = 2) flat in vec4 mist;
layout(location = 0) out vec4 color;

void main() {
    float r2 = 1. - dot(quad, quad);
    if (r2 <= 0. || mist.x < .005) discard;
    float gap = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r - gl_FragCoord.z;
    if (gap <= 0.) discard;
    float edge = clamp(.52 * mist.w, .11, .42);
    float soft = smoothstep(0., max(.000001, edge * mist.y * gl_FragCoord.w * gl_FragCoord.w), gap);
    vec2 p = vec2(.83 * detail.x + .36 * detail.y, 1.64 * detail.z - 1.28 * detail.y);
    vec2 warp = vec2(noise(p * .97), noise(p * 1.37 + 23.)) - .5;
    p += .53 * warp;
    float curl = noise(p * vec2(1.68, 2.35));
    float wisps = noise(p * vec2(3.76, 8.6)) + .37 * noise(p * vec2(8.1, 18.2));
    float dust = smoothstep(.2, 1., .77 * curl + .43 * wisps);
    float alpha = .214 * mist.x * pc.light.w * soft * r2 * r2 * (.19 + .81 * dust);
    vec3 tint = mix(pc.shade.rgb, pc.light.rgb, .57 + .43 * mist.z) * vec3(1.55, 1.94, 2.03);
    color = vec4(tint * alpha, alpha);
}

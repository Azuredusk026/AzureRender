#version 450
layout(binding = 1) uniform sampler2D sceneDepth;
layout(push_constant) uniform Light { vec4 light, shade; } pc;
layout(location = 0) in vec2 quad;
layout(location = 1) in vec4 particle;
layout(location = 0) out vec4 color;
void main() {
    float depth = texelFetch(sceneDepth, ivec2(gl_FragCoord.xy), 0).r;
    float gap = depth - gl_FragCoord.z;
    // Fade soft particles through the last few centimetres of depth.
    float soft = smoothstep(0., max(.000001, .064 * particle.z * gl_FragCoord.w * gl_FragCoord.w), gap);
    float alpha = clamp(1. - dot(quad, quad), 0., 1.);
    alpha = clamp(alpha * alpha * particle.x * pc.light.w * soft, 0., 1.);
    vec3 tint = mix(pc.shade.rgb, pc.light.rgb, particle.w);
    color = vec4(tint * particle.y * alpha, alpha);
}

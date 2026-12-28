#version 450

// The material renderer supplies linear radiance and a world-space contour
// normal with participation in alpha. Lighting is identical for every binding.
layout(location = 0) in vec2 screenUv;
#if defined(AZURE_INPUT_ATTACHMENT)
layout(input_attachment_index=0, set=0, binding=0) uniform subpassInput materialImage;
layout(input_attachment_index=1, set=0, binding=1) uniform subpassInput normalImage;
#else
layout(set=0, binding=0) uniform sampler2D materialImage;
layout(set=0, binding=1) uniform sampler2D normalImage;
#endif
#if defined(AZURE_LOCAL_DYNAMIC)
layout(location=3) out vec4 result;
#else
layout(location=0) out vec4 result;
#endif
layout(push_constant) uniform Style {
    float strength;
    float view;
    float threshold;
    float sceneLit;
} style;

void main() {
#if defined(AZURE_INPUT_ATTACHMENT)
    vec4 material = subpassLoad(materialImage);
    vec4 surface = subpassLoad(normalImage);
#else
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 material = texelFetch(materialImage, pixel, 0);
    vec4 surface = texelFetch(normalImage, pixel, 0);
#endif
    vec3 normal = surface.xyz * 2.0 - 1.0;
    normal *= inversesqrt(max(dot(normal, normal), 1e-6));
    float threshold = clamp(style.threshold, 0.0, 1.0);
    float fill = dot(normal, normalize(vec3(-0.68, 0.43, 0.59)));
    float band = smoothstep(threshold-0.045, threshold+0.045, fill);
    float edge = smoothstep(0.46, 0.57, dot(normal, normalize(vec3(0.78, 0.57, -0.26))));
    float s = clamp(style.strength, 0.0, 2.0);
    vec3 chroma = mix(vec3(0.91, 0.91, 0.98), vec3(1.055, 1.025, 0.995), band);
    vec3 sheen = vec3(0.032, 0.043, 0.072) * edge * (0.68 + 0.32 * style.sceneLit);
    vec3 lit = material.rgb * chroma + sheen;
    vec3 delta = (lit - material.rgb) * surface.a * s;
    result = vec4(max(material.rgb + delta, vec3(0.0)), material.a);
    if (style.view == 1.0) result = material;
    if (style.view == 2.0) {
        float vis = (0.52 * band + 0.37 * edge) * s;
        result = vec4(mix(vec3(0.014), vec3(0.095 + vis), surface.a), 1.0);
    }
}

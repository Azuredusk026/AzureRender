#ifndef AZURE_REFLECTION_BILINEAR_GLSL
#define AZURE_REFLECTION_BILINEAR_GLSL
// Include after the view-specific computedScreenReflection binding.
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
#endif

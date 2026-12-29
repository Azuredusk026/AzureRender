// Linear RGB -> CAT02 cone responses -> adapted linear RGB. Positive
// temperature warms the display, positive tint moves green towards magenta.
vec3 whiteBalanceCat02(vec3 linearRgb, vec2 controls) {
    if (all(equal(controls, vec2(0.0)))) return linearRgb;
    const mat3 toLms = mat3(0.390405, 0.070842, 0.023109,
                            0.549941, 0.963172, 0.128021,
                            0.008926, 0.001358, 0.936245);
    const mat3 toRgb = mat3(2.85847, -0.210182, -0.041812,
                            -1.62879, 1.1582, -0.118169,
                             -0.024891, 0.000324, 1.06867);
    vec2 p = controls * 0.01;
    vec3 gains = exp2(vec3(0.10, -0.04, -0.65) * p.x + vec3(0.06, -0.20, 0.18) * p.y);
    return max(toRgb * ((toLms * linearRgb) * gains), vec3(0.0));
}

// Protect neutral colours, saturated pigments and high dynamic range glints.
// Scale chroma about Y. A single gain for all channels prevents hue rotation
// when the weakest channel reaches black.
vec3 adaptiveChroma(vec3 rgb, float amount) {
    float y = dot(rgb, vec3(.2126, .7152, .0722));
    float lo = min(rgb.r, min(rgb.g, rgb.b));
    float hi = max(rgb.r, max(rgb.g, rgb.b));
    float muted = clamp(lo / max(hi, 1e-6), 0.0, 1.0);
    float gain = max(0.0, 1.0 + .5 * amount * (amount > 0.0 ? muted * muted : 1.0));
    return max(vec3(0.0), vec3(y) + (rgb - y) * gain);
}

// DisplayChroma.hpp specifies the compact layout for the 128-byte main pass.
vec3 balanceDisplayWhite(vec3 rgb, vec2 controls) {
    ivec2 b = ivec2(controls) & 255;
    if (b.x <= 100 || b.x >= 156) {
        ivec2 white = ((b + 128) & 255) - 128;
        return whiteBalanceCat02(rgb, vec2(white));
    }
    if (b.x >= 152)
        return adaptiveChroma(rgb, float((b.x - 152) * 256 + b.y - 200) * .01);
    vec2 axes = (vec2(b.y & 15, b.y >> 4) - 7.0) / 7.0;
    return adaptiveChroma(whiteBalanceCat02(rgb, axes * abs(axes) * 100.0), float(b.x - 121) * .1);
}

// Keep middle tones unchanged. Compress high luminance with a smooth
// shoulder, retaining hue until the final gradual roll towards white.
vec3 neutralDisplay(vec3 color) {
    vec3 rgb = max(color, vec3(0.0));
    float peak = max(max(rgb.r, rgb.g), rgb.b);
    const float start = 0.76;
    if (peak <= start) return rgb;
    float over = peak - start;
    float shoulder = start + over / (1.0 + over / (1.0 - start));
    float whiten = (peak - shoulder) / (peak - shoulder + 4.0);
    return mix(rgb * (shoulder / peak), vec3(shoulder), whiten);
}

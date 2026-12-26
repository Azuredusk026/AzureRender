// Linear RGB -> CAT02 cone responses -> adapted linear RGB. Positive
// temperature warms the display, positive tint moves green towards magenta.
vec3 balanceDisplayWhite(vec3 linearRgb, vec2 controls) {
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

// Both HDR camera paths resolve coverage once, after tone mapping and LUT.
// A partial-coverage sample cannot be used as its own ungraded reference.
vec3 sceneDisplay(vec3 hdr, int tone, sampler2D lut, vec3 lutInfo, float contribution) {
    vec3 value = max(hdr, vec3(0));
    if (tone == 2) value = neutralDisplay(value);
    else if (tone == 1)
        value = clamp((value * (2.51 * value + .03)) / (value * (2.43 * value + .59) + .14), 0., 1.);
    else value = clamp(value, 0., 1.);
    if (lutInfo.x > 1.5 && contribution > 0.) {
        vec3 lookup = sampleColorGradingLut(lut, hdr, lutInfo.x, lutInfo.y, lutInfo.z);
        value = mix(value, lookup, contribution);
    }
    return value;
}

vec3 sceneCoverage(vec3 original, vec3 display, float amount) {
    return mix(clamp(original, 0., 1.), display, clamp(amount, 0., 1.));
}

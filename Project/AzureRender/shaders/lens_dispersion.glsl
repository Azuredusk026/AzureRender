// Gather order is (x0,y1), (x1,y1), (x1,y0), (x0,y0).
float lensBilinear(vec4 samples, vec2 fraction) {
    return mix(mix(samples.w, samples.z, fraction.x),
               mix(samples.x, samples.y, fraction.x), fraction.y);
}

// Positive coefficients sample closer to the optical centre. Red anchors the lens.
vec3 disperseLens(sampler2D source, vec2 uv, vec3 centre, vec2 coefficients) {
    if (all(equal(coefficients, vec2(0.0)))) return centre;
    vec2 delta = uv - vec2(0.5);
    vec2 radial = delta * length(delta);
    vec2 extent = vec2(textureSize(source, 0));
    vec2 halfPixel = 0.5 / extent;
    vec2 greenUv = clamp(uv - radial * coefficients.x, halfPixel, 1.0 - halfPixel);
    vec2 blueUv = clamp(uv - radial * coefficients.y, halfPixel, 1.0 - halfPixel);
    // The common attachment sampler also reads depth and uses nearest filtering.
    float green = lensBilinear(textureGather(source, greenUv, 1), fract(greenUv * extent - 0.5));
    float blue = lensBilinear(textureGather(source, blueUv, 2), fract(blueUv * extent - 0.5));
    return vec3(centre.r, coefficients.x == 0.0 ? centre.g : green,
                coefficients.y == 0.0 ? centre.b : blue);
}

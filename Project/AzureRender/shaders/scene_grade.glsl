// Linear scene-referred controls shared by the main and texture cameras.
// Keep radiance above white until the display transform.
vec3 relativeChroma(vec3 rgb, float amount) {
    float hi = max(rgb.r, max(rgb.g, rgb.b));
    float lo = min(rgb.r, min(rgb.g, rgb.b));
    if (hi == lo || amount == 0.0) return rgb;
    float weight = amount * (1.0 - clamp(hi - lo, 0.0, 1.0));
    float luma = dot(rgb, vec3(.299, .587, .114));
    return rgb * (1.0 + weight * (rgb - vec3(luma)));
}

// The level's radii are measured from the centre to the midpoint of
// an edge. Interpolate in squared distance without approximating a root.
float sceneVignette(vec2 uv, float inner, float outer, float amount) {
    vec2 centre = 2.0 * uv - 1.0;
    float span = outer * outer - inner * inner;
    float coverage = clamp((dot(centre, centre) - inner * inner) / max(span, 1.e-6), 0.0, 1.0);
    return 1.0 - amount * coverage;
}

struct SceneGrade {
    vec3 tint;
    float vibrance;
    float contrast;
    float exposureEv;
    float saturation;
    float vignette;
    float inner;
    float outer;
    vec3 lift;
    vec3 gamma;
    vec3 gain;
};

vec3 gradeSceneRadiance(vec3 hdr, vec2 uv, SceneGrade grade) {
    vec3 rgb = relativeChroma(hdr, grade.vibrance) * grade.tint;
    rgb = ((rgb - .5) * grade.contrast + .5) * exp2(grade.exposureEv);
    rgb *= sceneVignette(uv, grade.inner, grade.outer, grade.vignette);
    // Negative excursions from scene contrast map to black at the input
    // of the colour wheels. Preserve over-white energy and signed lift.
    rgb = max(rgb, vec3(0.0));
    rgb = max(vec3(0.0), rgb * grade.gain * (1.0 - grade.lift) + grade.lift);
    if (any(notEqual(grade.gamma, vec3(1.0)))) rgb = pow(rgb, 1.0 / grade.gamma);
    if (grade.saturation != 1.0)
        rgb = mix(vec3(dot(rgb, vec3(.2126, .7152, .0722))), rgb, grade.saturation);
    return clamp(rgb, vec3(0.0), vec3(65504.0));
}

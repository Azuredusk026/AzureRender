// The optional quadratic shoulder meets the original linear ramp at T + k
// with unit slope. k = 0 keeps the legacy per-channel hard threshold.
vec3 extractBloom(vec3 radiance, float threshold, float softKnee) {
    vec3 delta = radiance - threshold;
    float k = threshold * softKnee;
    if (k <= 1e-6) return max(delta, vec3(0.0));
    vec3 d = clamp(delta + k, 0.0, 2.0 * k);
    return max(delta, d * d * (0.25 / k));
}

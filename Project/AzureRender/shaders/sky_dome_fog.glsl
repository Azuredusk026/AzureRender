// Project a finite, camera-centred fog shell onto a distant background.
// Stops are distances in sqrt(world units). Interpolate RGBA at the
// background depth, independently of the height mask on the dome.
vec4 domeFogRamp(float depth, vec4 stops, vec4 colors[5]) {
    float start = 0.;
    for (int i = 0; i < 4; ++i) {
        if (depth <= stops[i])
            return mix(colors[i], colors[i + 1], (depth - start) / (stops[i] - start));
        start = stops[i];
    }
    return colors[4];
}

vec3 domeFog(sampler2D noiseMap, vec3 radiance, vec3 ray, float range, float altitude, vec3 sun,
             vec4 stops, vec4 colors[5], vec4 settings, vec4 variation, vec4 flare, vec4 opposite,
             vec3 sunFilter, DomeFilter grade) {
    if (settings.x <= 0. || settings.y <= 0. || range <= 0.) return radiance;
    float distanceToEye = range;
    if (variation.x > 0.) {
        vec2 uv = ray.xz * (range / (10. * variation.y));
        float turbulence = texture(noiseMap, uv).r;
        float fade = max(0., 1. - range / variation.z);
        distanceToEye *= mix(1., turbulence, fade * variation.x);
    }
    float depth = sqrt(distanceToEye) * settings.x;
    vec4 fog = domeFogRamp(depth, stops, colors);
    float opacity = fog.a * min(1., depth);
    // Height is a fraction of the full dome diameter. A zero transition
    // gives a hard horizon without evaluating 0/0 on a horizontal ray.
    float height = settings.w > 0. ? settings.z - .5 * altitude / settings.w
                                   : (altitude > 0. ? 0. : settings.z);
    float weight = opacity * clamp(settings.y * clamp(height, 0., 1.), 0., 1.);
    vec3 stretched = normalize(ray * vec3(1., variation.w, 1.));
    float forward = .5 + .5 * dot(stretched, sun);
    float daylight = pow(clamp(flare.a * forward, 0., 1.), opposite.a);
    float back = pow(clamp(flare.a * dot(ray, -sun), 0., 1.), 3. * opposite.a);
    vec3 source = domeEmission(flare.rgb, grade) * sunFilter * min(1., daylight * opacity * 1.5)
                + domeEmission(opposite.rgb, grade) * opacity * back;
    float value = max(fog.r, max(fog.g, fog.b));
    return mix(radiance, domeColor(fog.rgb, grade) + source * value, weight);
}

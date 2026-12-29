// Angular scattering and distant cloud banks. Inputs are world directions,
// scene-linear radiance and a ray footprint in radians, independent of time.
vec3 skyScatter(vec3 base, vec3 ray, vec3 sun, float altitude, SkyDetail d, out float phase) {
    float sunlit = smoothstep(-.14, .02, sun.y);
    float mu = clamp(.5 + .5 * dot(ray, sun), 0., 1.);
    phase = sunlit * pow(mu, d.highlight.a);
    float path = exp2(-max(altitude, 0.) * 9.);
    float lowSun = sunlit * (1. - smoothstep(.10, .55, sun.y));
    vec3 haze = mix(base, d.haze.rgb, path * mix(.07, .24, sunlit));
    // A broad aureole colours the atmosphere at grazing incidence. Keep
    // the narrow HDR lobe separate from the hue of the scattering medium.
    float peak = max(d.highlight.r, max(d.highlight.g, d.highlight.b));
    vec3 scattered = d.highlight.rgb / max(1., peak);
    float aureole = lowSun * pow(mu, 2.) * (1. - smoothstep(.15, .75, altitude));
    haze = mix(haze, scattered * (.80 + .32 * path), aureole);
    vec3 glint = d.highlight.rgb * phase * (.025 + .075 * path);
    return mix(base, haze + glint, d.cloud.a);
}

// Distant cumulus occupy the horizon only. The rear layer is visible
// between heads of the nearer layer. Both dissolve into the lower haze.
vec3 skyCloudBank(vec3 sky, vec2 uv, float altitude, float footprint,
                  float phase, float polarFade, SkyDetail d) {
    float height = d.highCloud.w;
    if (height <= 0. || d.incident.w <= 0. || altitude > .28 || altitude < -.24) return sky;
    float roll = d.haze.w;
    float softness = max(.0025 * d.layers.y, 1.25 * footprint);
    float deck = skyNoise(vec2(uv.x * 17., 2.9), 17.);
    float grain = skyNoise(uv * vec2(233., 181.) + 1.6, 233.);
    float crest = .083 * cloudCrest(uv.x, 51., 7.4) + .029 * cloudCrest(uv.x, 131., 1.6);
    float top = height * mix(.105, .135 * (deck - .40) + crest, roll);
    top += roll * height * (grain - .5) * .018;
    float front = smoothstep(-softness, softness, top - altitude);
    float lining = 1. - smoothstep(0., .019, abs(top - altitude));
    float body = smoothstep(.0, .093, top - altitude);
    vec3 base = mix(d.horizon.rgb, d.cloud.rgb, d.cloud.a);
    vec3 incident = d.highlight.rgb * (phase * d.cloud.a);
    vec3 tint = mix(base, sky, .28 * body + .10 * (1. - grain));
    tint += incident * (.015 + .063 * lining);
    float veil = 0.;
    if (d.effects.w > .5 && d.layers.x > 0.) {
        float ridge = cloudCrest(uv.x, 37., 3.8) * .105 + .048 * cloudCrest(uv.x, 91., 2.4);
        float rearTop = height * mix(.135, ridge + .08 * (.55 - deck), roll);
        veil = smoothstep(-2. * softness, 2. * softness, rearTop - altitude) * d.layers.x;
        if (d.effects.w > 1.5) {
            float flecks = skyNoise(uv * vec2(391., 316.) + 3.6, 391.);
            tint *= 1. + .11 * (flecks - .5) * d.layers.x;
        }
    }
    float extinction = smoothstep(-.22, -.03, altitude) * polarFade * d.incident.w;
    vec3 rear = mix(sky, mix(base, d.highCloud.rgb, .18), .56 * veil);
    return mix(sky, mix(rear, tint, front), extinction);
}

// Directional, periodic sky. Keep noise, stars and cloud edges independent
// of the frame counter, camera position, resolution and sampling jitter.
float skyHash(vec2 cell, float period) {
    cell.x = mod(cell.x, period);
    vec3 p = fract(cell.xyx * vec3(.1031, .1030, .0973));
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float skyNoise(vec2 coord, float period) {
    vec2 cell = floor(coord);
    vec2 f = fract(coord);
    f = f * f * (3.0 - 2.0 * f);
    vec2 lower = vec2(skyHash(cell, period), skyHash(cell + vec2(1, 0), period));
    vec2 upper = vec2(skyHash(cell + vec2(0, 1), period), skyHash(cell + 1.0, period));
    vec2 row = mix(lower, upper, f.y);
    return mix(row.x, row.y, f.x);
}

// One star per occupied angular cell. Integrate the footprint when the
// projected diameter drops below one pixel, preserving its radiant energy.
vec3 skyStars(vec2 uv, float footprint, float cells, float seed) {
    vec2 q = uv * cells + seed;
    vec2 cell = floor(q);
    float magnitude = skyHash(cell, cells);
    vec2 offset = vec2(skyHash(cell + 13.0, cells), skyHash(cell - 71.0, cells));
    vec2 delta = fract(q) - (.18 + .64 * offset);
    float radius = mix(.024, .075, pow(magnitude, 12.0));
    float width2 = radius * radius + .14 * pow(footprint * cells, 2.0);
    float core = exp(-dot(delta, delta) / width2) * radius * radius / width2;
    vec3 tint = mix(vec3(.58, .77, 1.0), vec3(1.0, .89, .72), offset.x);
    return tint * core * smoothstep(.64, 1.0, magnitude) * 4.5;
}

vec3 azureLayeredSky(vec3 direction, vec3 tint, float coverage, float stars, float horizon) {
    const float tau = 6.283185307;
    float altitude = direction.y - horizon;
    float azimuth = atan(direction.z, abs(direction.x) + abs(direction.z) > 0.0 ? direction.x : 1.0);
    vec2 uv = vec2(azimuth, altitude) / tau;
    // Use ray differentials, never the discontinuous azimuth derivative.
    float pixel = max(length(dFdx(direction)), length(dFdy(direction))) / tau;
    float polarFade = 1.0 - smoothstep(.8, 1.0, abs(direction.y));
    float dusk = smoothstep(.0, .6, tint.r - tint.b);
    float night = 1.0 - smoothstep(.15, .55, max(tint.r, max(tint.g, tint.b)));
    float high = smoothstep(-.10, .43, altitude);
    vec3 zenith = tint * mix(vec3(.20, .48, 1.0), vec3(.86, .42, 1.6), dusk);
    vec3 haze = mix(tint * vec3(1.35, 1.23, 1.0), vec3(1.9, .61, .18), dusk);
    vec3 sky = mix(haze, zenith, high);
    float upper = smoothstep(-.12, .04, altitude);
    if (stars > 0.0) {
        vec3 field = skyStars(uv, pixel, 360.0, 0.0) + .24 * skyStars(uv, pixel, 720.0, 11.0);
        sky += field * stars * upper * polarFade;
    }
    if (coverage > 0.0) {
        vec2 p = uv * vec2(32.0, 47.0) + vec2(3.7, -1.2);
        float bank = skyNoise(p, 32.0);
        float billow = skyNoise(p * 2.0 + 11.0, 64.0);
        float edge = skyNoise(p * 5.0 + 13.0, 160.0);
        float detail = skyNoise(p * 12.0, 384.0);
        float cloud = .48 * bank + .31 * billow + .15 * edge + .06 * detail;
        // A low bank with a flatter base and a second diffuse high layer.
        float shape = cloud + .11 - .9 * abs(altitude - .095) - .25 * (1.0 - upper);
        float threshold = 1.02 - .95 * coverage;
        float softness = mix(.025, .15, smoothstep(.52, .95, coverage));
        float opacity = smoothstep(threshold - softness, threshold + softness, shape);
        float top = smoothstep(.018, .22, altitude + .11 * (billow - .5));
        float lining = 1.0 - smoothstep(.0, .095, abs(shape - threshold));
        vec3 base = mix(tint * vec3(.96, 1.07, 1.1), vec3(.82, .22, .14), dusk);
        vec3 light = mix(vec3(1.86, 1.91, 1.96), vec3(2.2, .82, .26), dusk);
        light = mix(light, tint * vec3(1.5, 1.35, 1.22), night);
        vec3 cloudColor = mix(base, light, clamp(.22 + .55 * top + .25 * lining + .4 * (edge - .5), .0, 1.0));
        cloudColor *= 1.0 - .46 * smoothstep(.68, 1.0, coverage);
        sky = mix(sky, cloudColor, opacity * polarFade);
    }
    return sky;
}

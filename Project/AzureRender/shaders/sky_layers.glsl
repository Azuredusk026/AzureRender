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

// Union of neighbouring spherical caps. Longitude wraps even at the seam.
// A second row fills gaps between the large cumulus heads.
float cloudCrest(float longitude, float count, float seed) {
    float x = longitude * count + seed;
    float height = 0.0;
    for (int i = -1; i <= 1; ++i) {
        float cell = floor(x) + float(i);
        float radius = .36 + .58 * skyHash(vec2(cell, seed), count);
        float distanceX = x - cell - .5;
        height = max(height, radius * radius - distanceX * distanceX);
    }
    return sqrt(height);
}

// One star per occupied angular cell. Integrate the footprint when the
// projected diameter drops below one pixel, preserving its radiant energy.
vec3 skyStars(vec2 uv, float footprint, float cells, float seed, vec2 radii) {
    vec2 q = uv * cells + seed;
    vec2 cell = floor(q);
    float magnitude = skyHash(cell, cells);
    vec2 offset = vec2(skyHash(cell + 13.0, cells), skyHash(cell - 71.0, cells));
    vec2 delta = fract(q) - (.18 + .64 * offset);
    float radius = mix(radii.x, radii.y, pow(magnitude, 8.0));
    float width2 = radius * radius + .14 * pow(footprint * cells, 2.0);
    float core = exp(-dot(delta, delta) / width2) * radius * radius / width2;
    vec3 tint = mix(vec3(.58, .77, 1.0), vec3(1.0, .89, .72), offset.x);
    return tint * core * smoothstep(.52, 1.0, magnitude);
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
    vec3 zenith = tint * mix(vec3(.26, .47, 1.0), vec3(.86, .42, 1.6), dusk);
    vec3 haze = mix(tint * vec3(1.35, 1.23, 1.0), vec3(1.9, .61, .18), dusk);
    vec3 sky = mix(haze, zenith, high);
    float upper = smoothstep(-.12, .04, altitude);
    if (stars > 0.0) {
        // Fainter stars form loose clusters. Keep both populations periodic
        // and compress coincident cores before applying the scene intensity.
        float density = skyNoise(uv * vec2(24.0, 42.0) + vec2(18.1, -3.7), 24.0);
        float cluster = smoothstep(.25, .8, density);
        vec3 field = 1.66 * skyStars(uv, pixel, 480.0, 0.0, vec2(.039, .061));
        field += mix(.67, 1.61, cluster) * skyStars(uv, pixel, 960.0, 11.0, vec2(.071, .095));
        float peak = max(field.r, max(field.g, field.b));
        sky += field * (stars * upper * polarFade / (1.0 + .18 * peak));
    }
    if (coverage > 0.0) {
        vec2 p = uv * vec2(32.0, 47.0) + vec2(3.7, -1.2);
        float bank = skyNoise(p, 32.0);
        float billow = skyNoise(p * 2.0 + 11.0, 64.0);
        float edge = skyNoise(p * 5.0 + 13.0, 160.0);
        float detail = skyNoise(p * 12.0, 384.0);
        float cloud = .48 * bank + .31 * billow + .15 * edge + .06 * detail;
        float deck = skyNoise(vec2(uv.x * 15.0, 2.9), 15.0);
        float overcast = smoothstep(.64, .92, coverage);
        float size = clamp(coverage * 2.0, .0, 1.25);
        float crest = .085 * cloudCrest(uv.x, 46.0, 7.4) + .032 * cloudCrest(uv.x, 103.0, 1.6);
        float topY = (.02 + .095 * deck + crest) * size + .016 * (detail - .5);
        float bottomY = .015 + .042 * (cloud - .5);
        float edgeY = min(topY - altitude, altitude - bottomY);
        float softness = max(.003, pixel * tau * 1.2);
        float opacity = smoothstep(-softness, softness, edgeY)
            * smoothstep(.54 - coverage, .68 - coverage, deck + .14 * (bank - .5));
        float distant = smoothstep(.50, .61, cloud) * (1.0 - smoothstep(.04, .13, abs(altitude - .025)));
        opacity = max(opacity, .58 * distant * size);
        opacity = mix(opacity, .64 + .33 * cloud, overcast);
        float top = smoothstep(.02, .20, altitude + .11 * (billow - .5));
        float lining = 1.0 - smoothstep(.0, .024, abs(topY - altitude));
        vec3 base = mix(tint * vec3(.96, 1.07, 1.1), vec3(.82, .22, .14), dusk);
        vec3 light = mix(vec3(1.28, 1.75, 1.93), vec3(1.82, .58, .17), dusk);
        light = mix(light, tint * vec3(1.5, 1.35, 1.22), night);
        vec3 cloudColor = mix(base, light, clamp(.22 + .55 * top + .25 * lining + .26 * (edge - .5), .0, 1.0));
        cloudColor = mix(cloudColor, tint * (1.32 - .38 * high + .24 * (cloud - .5)), overcast);
        sky = mix(sky, cloudColor, opacity * polarFade);
    }
    return sky;
}

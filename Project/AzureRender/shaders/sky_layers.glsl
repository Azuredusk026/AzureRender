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

#include "sky_weather.glsl"
#include "sky_atmosphere.glsl"

vec3 azureLayeredSky(vec3 direction, vec3 tint, float coverage, float stars, float horizon,
                     SkyDetail detail, vec2 screen) {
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
    sky = mix(sky, mix(detail.horizon.rgb, detail.zenith.rgb, high), detail.zenith.a);
    float authored = detail.cloud.w;
    float phase = 0.0;
    if (authored > 0.0) {
        vec3 ray = detail.incident.xyz;
        float len2 = dot(ray, ray);
        vec3 sun = len2 > 1e-8 ? -ray * inversesqrt(len2) : vec3(0, 1, 0);
        sky = skyScatter(sky, direction, sun, altitude, detail, phase);
        haze = mix(haze, detail.haze.rgb, authored);
        // The source supplies a stellar radiance. Atmospheric contrast falls
        // as the sun rises, even if a non-zero stellar field is still bound.
        float dark = 1. - smoothstep(-.25, .035, sun.y);
        stars *= mix(1., dark / (1. + stars), authored);
    }
    float upper = smoothstep(-.12, .04, altitude);
    if (detail.effects.x > 0.0)
        sky += skyAurora(uv, detail, altitude) * upper * polarFade;
    if (stars > 0.0 && detail.layers.w > 0.0) {
        // Fainter stars form loose clusters. Keep both populations periodic
        // and compress coincident cores before applying the scene intensity.
        float density = skyNoise(uv * vec2(24.0, 42.0) + vec2(18.1, -3.7), 24.0);
        float cluster = smoothstep(.25, .8, density);
        vec3 field = 1.66 * skyStars(uv, pixel, 480.0, 0.0, vec2(.039, .061));
        field += mix(.67, 1.61, cluster) * skyStars(uv, pixel, 960.0, 11.0, vec2(.071, .095));
        // Concentrate faint stars in irregular dust lanes. Keep a population
        // of isolated bright stars so the dark gaps remain legible.
        if (detail.layers.z > 0.0 || detail.layers.w > 1.0) {
            vec2 shifted = uv + vec2(fract(detail.effects.y * .61803), .0);
            float lane = skyNoise(shifted * vec2(43., 80.) + vec2(3.7, 1.1), 43.);
            float dust = skyNoise(shifted * vec2(113., 186.) - 13.1, 113.);
            float group = smoothstep(.48, .79, .71 * lane + .29 * dust);
            field *= mix(1., .14 + group * 2.65, detail.layers.z);
            float extra = max(0., detail.layers.w - 1.0);
            if (detail.effects.w > .5 && extra > 0.) {
                float gain = extra * mix(1., .085 + 4.6 * group, detail.layers.z);
                field += gain * skyStars(shifted, pixel, 1392., 33., vec2(.080, .118));
                if (detail.effects.w > 1.5)
                    field += .61 * gain * skyStars(shifted, pixel, 2048., -8., vec2(.090, .125));
            }
            sky += vec3(.064, .078, .10) * (group * dust * upper * polarFade * stars * detail.layers.z)
                 * mix(1., .16, authored);
        }
        field *= min(detail.layers.w, 1.);
        float peak = max(field.r, max(field.g, field.b));
        sky += field * (stars * upper * polarFade / (1.0 + mix(.18, 4., authored) * peak));
    }
    sky = skyCloudBank(sky, uv, altitude, pixel * tau, phase, polarFade, detail);
    if (coverage > 0.0) {
        vec2 p = uv * vec2(32.0, 47.0) + vec2(3.7, -1.2);
        float bank = skyNoise(p, 32.0);
        float billow = skyNoise(p * 2.0 + 11.0, 64.0);
        float edge = skyNoise(p * 5.0 + 13.0, 160.0);
        float grain = skyNoise(p * 12.0, 384.0);
        float cloud = .48 * bank + .31 * billow + .15 * edge + .06 * grain;
        float deck = skyNoise(vec2(uv.x * 15.0, 2.9), 15.0);
        float overcast = smoothstep(.64, .92, coverage);
        float size = clamp(coverage * 2.0, .0, 1.25);
        float crest = .085 * cloudCrest(uv.x, 46.0, 7.4) + .032 * cloudCrest(uv.x, 103.0, 1.6);
        float topY = (.02 + .095 * deck + crest) * size + .016 * (grain - .5);
        float bottomY = .015 + .042 * (cloud - .5);
        float edgeY = min(topY - altitude, altitude - bottomY);
        float softness = max(.003 * detail.layers.y, pixel * tau * 1.2);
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
        if (authored > 0.) {
            // The bright fringe is thin and directional. The shaded body
            // retains its own chromaticity even under a fully overcast sky.
            base = mix(base, detail.cloud.rgb, authored);
            float forward = phase * mix(.15, 1., lining);
            light = mix(light, detail.cloud.rgb + detail.highlight.rgb * forward, authored);
        }
        vec3 cloudColor = mix(base, light, clamp(.22 + .55 * top + .25 * lining + .26 * (edge - .5), .0, 1.0));
        vec3 deckColor = mix(tint, detail.cloud.rgb, authored);
        cloudColor = mix(cloudColor, deckColor * (1.32 - .38 * high + .24 * (cloud - .5)), overcast);
        if (detail.layers.x > .0) {
            // A hazy far bank, side-lit middle towers and a broken foreground
            // shelf are composed from back to front in angular space.
            float strength = detail.layers.x * min(1., size) * polarFade;
            float farTop = .042 + .095 * bank + .094 * cloudCrest(uv.x, 37., 3.8)
                         + .026 * cloudCrest(uv.x, 127., 8.3) + .008 * (grain - .5);
            float falloff = .003 + .75 * softness;
            float farCloud = smoothstep(-falloff, falloff, farTop - altitude)
                           * smoothstep(.20, .63, .72 * billow + .28 * edge) * upper;
            vec3 highMist = mix(haze, light, .33 + .27 * bank);
            sky = mix(sky, highMist, .48 * strength * farCloud);
            float volume = smoothstep(.018, .162, topY - altitude + .035 * (.5 - billow));
            cloudColor *= 1. + strength * (.12 * lining + .14 * (edge - .5) - .18 * volume);
            if (detail.effects.w > .5) {
                float ridge = .034 + .078 * cloudCrest(uv.x, 67., 9.8) + .033 * edge;
                float shelf = smoothstep(-2. * softness, 2. * softness, ridge - altitude);
                float cut = smoothstep(.27, .70, .37 * bank + .63 * edge);
                vec3 front = mix(base, light, .32 + .37 * smoothstep(.01,.13,altitude));
                cloudColor = mix(cloudColor, front, strength * cut * shelf * (1. - overcast));
                if (detail.effects.w > 1.5) {
                    float wisps = skyNoise(uv * vec2(29.,174.) + 17.2, 29.);
                    float streak = smoothstep(.51,.79,.42 * wisps + .36 * billow + .15 * edge + .07 * grain);
                    float cirrus = streak * skyCoverage(abs(altitude - .29) - .09, .12);
                    vec3 veil = mix(light, detail.highCloud.rgb, authored);
                    sky = mix(sky, veil, .12 * strength * cirrus * (1. - overcast));
                    cloudColor *= 1. + strength * overcast * .23 * (wisps - .5);
                }
            }
        }
        sky = mix(sky, cloudColor, opacity * polarFade);
    }
    if (detail.horizon.w > 0.)
        sky = mix(sky, skyCity(sky, uv, detail, altitude, pixel * tau), polarFade);
    if (detail.particles.x > .5 && detail.particles.y > .0)
        sky = skyPrecipitation(sky, screen, detail);
    // An older host writes zero into the reserved component.
    return sky * (1.0 + detail.tint.w);
}

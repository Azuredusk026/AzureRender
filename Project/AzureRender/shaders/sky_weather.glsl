// std140 layout shared by every procedural sky pass. Effects are opt-in.
// xyzw are documented by the corresponding fields of SkyDetailUniform.
struct SkyDetail {
    vec4 layers;    // cloud depth, edge softness, clustering, density
    vec4 zenith;    // linear RGB, custom gradient weight
    vec4 horizon;   // linear RGB, urban glow
    vec4 particles; // primitive, occupancy, size, wind
    vec4 effects;   // aurora, seed, 256 second phase, quality tier
    vec4 tint;      // particle RGB gain, visible background scale minus one
    vec4 cloud;     // linear cloud scattering, authored lighting weight
    vec4 highlight; // lit cloud edge radiance, forward scattering exponent
    vec4 highCloud;
    vec4 haze;
    vec4 incident;  // incoming light ray in world space
};

const float skyTau = 6.283185307;

float skyCoverage(float d, float width) {
    return 1.0 - smoothstep(-width, width, d);
}

// Aurora sheets are periodic in longitude and time. Ridges and vertical
// filaments share a common baseline so the light folds as a single curtain.
vec3 skyAurora(vec2 uv, SkyDetail s, float altitude) {
    float longitude = uv.x * skyTau;
    float phase = s.effects.z * skyTau;
    float angle = longitude * 5.0 + phase * 9.0 + s.effects.y;
    float curve = .20 + .060 * sin(angle) + .036 * sin(3.0 * longitude - 6.0 * phase);
    float fold = skyNoise(vec2(uv.x * 73.0 + 73.0 * s.effects.z, 4.9), 73.0);
    float h = altitude - curve + .050 * fold;
    float beam = skyNoise(vec2(uv.x * 146.0 + 146.0 * s.effects.z + h * 3.0, 1.9), 146.0);
    if (s.effects.w > .5)
        beam *= .55 + skyNoise(vec2(uv.x * 539.0 + 539.0 * s.effects.z + h * 10.0, 3.0), 539.0);
    float opacity = smoothstep(-.025, .016, h) * exp(-max(0.0, h) * 6.0);
    vec3 tint = mix(vec3(.10, .94, .64), vec3(.48, .18, .94), smoothstep(.022, .25, h));
    return tint * (opacity * (.16 + beam) * (.42 + .35 * sin(angle * 2.0)) * s.effects.x);
}

// Two depth bands of silhouettes, with soft, energy-limited distant lights.
vec3 skyCity(vec3 sky, vec2 uv, SkyDetail s, float altitude, float pixel) {
    for (int i = 0; i < 2; ++i) {
        if (i == 1 && s.effects.w < .5) break;
        float cells = i == 0 ? 126.0 : 78.0;
        float x = uv.x * cells + s.effects.y + float(i) * 4.7;
        float building = floor(x);
        float seed = skyHash(vec2(building, 5.5), cells);
        float height = (i == 0 ? .075 : .035) + .086 * seed * seed;
        float opacity = skyCoverage(altitude - height, max(pixel, .0005));
        vec2 grid = vec2(fract(x) * 5.0, altitude * 180.0);
        float lit = skyHash(vec2(building * 5.0, 0.0) + floor(grid), cells * 5.0);
        vec2 w = abs(fract(grid) - .5);
        float window = skyCoverage(max(w.x - .17, w.y - .12), clamp(pixel * 135., .04, .48));
        window *= smoothstep(.62, .93, lit) * smoothstep(0., .008, height - altitude);
        vec3 lights = mix(vec3(.27,.62,1.), vec3(1.,.51,.14), seed) * window * s.horizon.w;
        vec3 block = mix(sky * .17, sky * .42, float(i == 0)) + vec3(.012,.015,.03);
        sky = mix(sky, block + lights, opacity * min(s.horizon.w, 1.0));
    }
    return sky;
}

// A deterministic ring of sparks. Each trail has its own launch radius and
// follows the same gravity term as its tip. No full-screen exposure pulses.
vec3 skyBurst(vec2 p, SkyDetail s, float id, float aa) {
    float tick = s.effects.z * 64.0 + id * .319;
    float life = fract(tick);
    float key = mod(floor(tick) + s.effects.y, 64.0);
    vec2 rnd = vec2(skyHash(vec2(key,id),64.), skyHash(vec2(key,id + 3.7),64.));
    vec2 centre = vec2(.16 + .68 * rnd.x, .11 + .32 * rnd.y);
    p -= centre;
    p.y -= .09 * life * life;
    float r = length(p);
    float rays = 19.0 + floor(17.0 * rnd.y);
    float angle = atan(p.y, abs(p.x) + abs(p.y) > 0.0 ? p.x : 1.0) / skyTau;
    float ray = angle * rays + rnd.x;
    float travel = (.085 + .11 * skyHash(vec2(floor(ray), key), rays)) * s.particles.z;
    float head = travel * (1. - exp(-4. * life));
    float tail = head - travel * (.23 - .17 * life);
    float tangent = abs(fract(ray) - .5) * skyTau * r / rays;
    float tip = skyCoverage(max(tangent - .0015, max(r - head, tail - r)), aa);
    vec3 hue = mix(vec3(1.0,.25,.16), vec3(.36,.55,1.), rnd.x);
    float fade = smoothstep(.0,.08,life) * (1. - smoothstep(.42,.93,life));
    return (hue + .45 * smoothstep(tail,head,r)) * (tip * fade * 1.8 * s.particles.y);
}

// Screen-space weather exists only in the background pass. Opaque surfaces,
// mullions and characters retain their depth coverage. Layers differ in cell
// size and velocity. Each primitive stays inside its own cell at all times.
vec3 skyPrecipitation(vec3 sky, vec2 screen, SkyDetail s) {
    vec2 texel = max(fwidth(screen), vec2(.000001));
    float aspect = texel.y / texel.x;
    vec2 p = vec2(screen.x * aspect, screen.y);
    int kind = int(s.particles.x);
    if (kind == 6) {
        vec2 q = p / aspect;
        vec3 burst = skyBurst(q, s, 0., texel.x);
        if (s.effects.w > .5) burst += skyBurst(q, s, 1., texel.x);
        if (s.effects.w > 1.5) burst += skyBurst(q, s, 2., texel.x);
        return sky + s.tint.rgb * burst;
    }
    float wind = s.particles.w;
    float phase = s.effects.z;
    bool rain = kind == 1;
    bool rise = kind == 4 || kind == 5;
    for (int i = 0; i < 3; ++i) {
        if (float(i) > s.effects.w) break;
        float depth = float(i);
        float cells = (rain ? 22.0 : 11.0) + depth * (rain ? 12.0 : 6.0);
        float freq = rain ? 29.0 : (kind == 3 ? 1.4 : 1.0);
        vec2 velocity = vec2(wind * (rain ? 4.0 : .9), freq * (rise ? -1. : 1.));
        velocity *= 1.0 + depth * .27;
        // Quantize to a full 64-cell period per cycle; no discontinuity at wrap.
        vec2 flow = round(velocity * 4.0);
        vec2 q = p * cells - 64.0 * fract(flow * phase);
        vec2 cell = mod(floor(q) + vec2(23.0, 43.0) * depth + s.effects.y, 64.0);
        float present = skyHash(cell, 64.0);
        if (present > s.particles.y) continue;
        float a = skyHash(cell + 19.2,64.);
        float b = skyHash(cell - 33.6,64.);
        vec2 delta = fract(q) - .5 - vec2(a - .5, b - .5) * (rain ? vec2(.40,.31) : vec2(.34,.36));
        float size = s.particles.z * mix(.66, 1.0, a);
        float aa = max(.0005, .68 * cells * texel.y);
        float alpha;
        vec3 tint;
        if (rain) {
            delta.x -= delta.y * wind * .135;
            float radius = min(.051, .015 * size);
            float halfLength = min(.295, .19 * size);
            float d = length(vec2(delta.x, max(0.0, abs(delta.y) - halfLength)));
            alpha = skyCoverage(d - radius, aa) * (.28 + .26 * smoothstep(-halfLength,halfLength,delta.y));
            tint = vec3(.62,.82,1.12);
        } else {
            float wave = skyTau * (phase * (24. + floor(23. * a)) + b);
            delta.x += .096 * sin(wave);
            float radius = min(.16, size * (kind == 3 ? .085 : .044));
            if (kind == 3) {
                float spin = wave + a * skyTau;
                delta = mat2(cos(spin),-sin(spin),sin(spin),cos(spin)) * delta;
                delta.x /= .34 + .48 * abs(sin(2.0 * wave));
                delta.x += .21 * abs(delta.y);
                float d = length(delta) + .28 * abs(delta.x);
                float notch = max(abs(delta.x) * 1.45, radius * .78 - delta.y);
                alpha = .86 * skyCoverage(max(d - radius, radius * .13 - notch), aa);
                tint = mix(vec3(.98,.23,.42), vec3(1.53,.91,1.02), smoothstep(-radius,radius,delta.y));
            } else if (kind == 5) {
                float rim = abs(length(delta) - radius);
                alpha = .54 * skyCoverage(rim - .16 * radius, aa);
                tint = mix(vec3(.25,.72,.91), vec3(.93,1.39,1.48), smoothstep(-radius, radius, -delta.y));
            } else {
                alpha = skyCoverage(length(delta) - radius, aa);
                tint = vec3(1.18,1.29,1.42);
                if (kind == 4) {
                    alpha = exp(-dot(delta,delta) / max(aa * aa, 1.8 * radius * radius)) * (.64 + .29 * sin(wave));
                    tint = vec3(2.6,1.61,.42);
                }
            }
        }
        sky = mix(sky, tint * s.tint.rgb, clamp(alpha * (1. - .17 * depth), .0, 1.));
    }
    return sky;
}

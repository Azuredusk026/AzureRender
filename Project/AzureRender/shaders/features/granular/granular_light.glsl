layout(binding = 3) uniform sampler2D sunDepth;

float visibility(vec3 p, vec3 n) {
    if (scene.splits.x <= 0.) return 1.;
    float z = dot(p - pc.eye.xyz, scene.forward.xyz);
    int c = z <= scene.splits.x ? 0 : z <= scene.splits.y ? 1 : z <= scene.splits.z ? 2 : 3;
    if (z > scene.splits[c]) return 1.;
    vec4 h = scene.cascades[c] * vec4(p + .009 * pc.sun.xyz + .004 * n, 1.);
    vec3 q = h.xyz / h.w;
    q.xy = .5 + .5 * q.xy;
    if (any(lessThan(q, vec3(0.))) || any(greaterThanEqual(q, vec3(1.)))) return 1.;
    ivec2 size = textureSize(sunDepth, 0) / 2;
    ivec2 start = ivec2(c & 1, c >> 1) * size;
    vec2 local = q.xy * vec2(size) - .5;
    ivec2 center = ivec2(floor(local + .5));
    vec2 f = local - vec2(center);
    float sum = 0.;
    // The shadow receiver is below the actor. A compact tent kernel keeps
    // the moving outline continuous as it crosses atlas texels.
    for (int j = -2; j <= 2; ++j) {
        for (int i = -2; i <= 2; ++i) {
            ivec2 delta = ivec2(i, j);
            ivec2 texel = start + clamp(center + delta, ivec2(0), size - 1);
            vec2 w = clamp(2.5 - abs(f - vec2(delta)), vec2(0.), vec2(2.));
            sum += w.x * w.y * step(q.z, texelFetch(sunDepth, texel, 0).r);
        }
    }
    return sum / 36.;
}

float hash(vec2 p) {
    vec3 a = fract(p.xyx * vec3(.1031, .11369, .13787));
    a += dot(a, a.yzx + 19.19);
    return fract((a.x + a.y) * a.z);
}
float noise(vec2 p) {
    vec2 f = fract(p), i = floor(p);
    f = f * f * (3. - 2. * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x),
               mix(hash(i + vec2(0, 1)), hash(i + 1.), f.x), f.y);
}

// Both ripple fields live in world space. Turn the texture along the wind
// and interpolate wavelength populations instead of stretching one sine.
vec2 ripples(vec2 xz, vec2 gradient, float footprint) {
    vec2 wind = normalize(vec2(.91, -.42) + .68 * gradient);
    vec2 p = xz * pc.sun.w;
    float drift = noise(p * .46) - .5;
    float patchiness = noise(p * .147 + 5.9) - .5;
    float bend = dot(p, vec2(.91, -.42)) + .28 * sin(dot(p, vec2(.6, 1.12)))
               + .032 * sin(dot(p, vec2(2.4, 2.9))) + .21 * drift + .57 * patchiness;
    // Short irregular crests interrupt the longer wind-aligned ridges.
    float eddy = noise(p * vec2(1.45, 1.13) + patchiness) - .5;
    bend += .048 * eddy + .014 * (noise(p * 3.17) - .5);
    float fine = 1. - smoothstep(.017, .068, footprint * pc.sun.w);
    float coarse = 1. - smoothstep(.042, .15, footprint * pc.sun.w);
    float a = 38. * bend + 2.1 * sin(p.y * 1.65);
    float b = 20. * bend + 1.6 * sin(p.x * 1.2 - p.y * .94);
    float weight = smoothstep(-.17, .29, dot(gradient, wind) + .47 * drift + .37 * patchiness + .22 * eddy);
    float detail = mix((cos(a) - .26 * sin(2. * a)) * fine, (cos(b) - .23 * sin(2. * b)) * coarse, weight);
    return wind * detail * (.047 + .05 * drift + .048 * patchiness + .024 * eddy);
}

// Continuous, band-limited grains on a rotated lattice. Two size bands
// keep highlights tied to the bed when the camera orbits or approaches.
float grains(vec2 xz, float footprint, float frequency) {
    vec2 p = mat2(.8, -.6, .6, .8) * xz * frequency;
    float n = noise(p);
    float fade = 1. - smoothstep(.46, 1.62, frequency * footprint);
    return fade * (max(n - .39, 0.) * .38 + .81 * smoothstep(.81, .99, n));
}

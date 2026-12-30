// A dome is a stereographic disc. xy is the scaled complex rotation,
// zw is the pole in texture coordinates. Keep the mapping continuous
// across the meridian and bounded in the hidden lower hemisphere.
bool usesDome(vec4 lens) { return any(notEqual(lens.xy, vec2(0))); }

vec2 domeUv(vec3 ray, vec4 lens) {
    vec2 axis = ray.xz / max(.5, 1. + ray.y);
    return lens.zw + axis.x * lens.xy + axis.y * vec2(-lens.y, lens.x);
}

float domeGradient(vec2 uv, float power) {
    vec2 p = uv - .5;
    return 1. - pow(min(1., 2. * dot(p, p)), power);
}

// The weather grade acts on each radiance source, before interpolation
// and compositing. V is not limited to display white. Hue is undefined
// at zero chroma, so a grey source stays neutral until the RGB tint.
struct DomeFilter {
    vec3 tint;
    float saturationOffset;
    float valueOffset;
};

vec3 domeColor(vec3 rgb, DomeFilter grade) {
    if (grade.saturationOffset == 0. && grade.valueOffset == 0.) return rgb * grade.tint;
    float hi = max(rgb.r, max(rgb.g, rgb.b));
    float span = hi - min(rgb.r, min(rgb.g, rgb.b));
    float value = max(0., hi + grade.valueOffset);
    if (span <= 0.) return value * grade.tint;
    float saturation = clamp(span / hi + grade.saturationOffset, 0., 1.);
    // Change chroma along the original hue without converting to a hue angle.
    vec3 hue = (rgb - hi) / span;
    return (1. + hue * saturation) * value * grade.tint;
}

vec3 domeEmission(vec3 source, DomeFilter grade) {
    return any(greaterThan(source, vec3(0))) ? domeColor(source, grade) : vec3(0);
}

// Sparse point sources have a different angular footprint from the
// galactic band. Modulate the point energy before limiting the star layer.
// The wider, tinted dust field stays in HDR and does not share this limit.
vec2 domeTile(vec2 uv, float tiles) {
    // Scale from the bottom edge after converting the source V to image space.
    return (uv - vec2(0, 1)) * tiles + vec2(0, 1);
}

vec3 domeStars(sampler2D stars, sampler2D field, sampler2D dust, sampler2D variation,
               vec2 uv, vec4 tiling, vec3 intensity, vec4 low, vec3 mid, vec3 high,
               float tier, bool modulated) {
    if (all(equal(intensity, vec3(0))) && (low.w <= 0. || !modulated)) return vec3(0);
    float points = texture(stars, domeTile(uv, tiling.w)).r;
    if (tier < .5) return clamp(intensity * points, 0., 1.);
    float radius2 = dot(uv - .5, uv - .5);
    float band = texture(field, uv).r * max(0., .3 - 2.5 * radius2);
    float grain = texture(dust, uv).r;
    float visibility = 1.;
    vec3 glow = vec3(0);
    if (modulated) {
        float broad = texture(variation, domeTile(uv, .1)).r;
        points = min(broad, points);
        float noise = texture(variation, uv * 2.).r;
        visibility = .2 * max(0., 1. - radius2) * noise;
        if (tier > 1.5) {
            float groups = texture(variation, uv * 3.).r;
            float detail = texture(variation, domeTile(uv, tiling.w)).r;
            band *= min(1. - .7 * groups, .3 + .875 * detail);
            float contrast = skyNoise(uv * 5., 1024.);
            visibility = .2 * max(0., 1. - radius2) * contrast
                       * min(noise, texture(variation, uv * 5.).r);
        }
        glow = low.rgb * texture(variation, domeTile(uv, tiling.x)).r
             + mid * texture(variation, domeTile(uv, tiling.y) + vec2(.04, -.04)).r
             + high * texture(variation, domeTile(uv, tiling.z) + vec2(.04, -.04)).r;
    }
    vec3 pointColor = intensity * (points * (visibility + band) + .2 * grain);
    return clamp(pointColor, 0., 1.) + band * low.w * glow;
}

// A continuous field keeps the contour connected as the camera rotates.
// The principal scale is a percentage of the dome. Reduce high frequency
// contrast once an octave is smaller than two screen samples.
float cloudVertex(vec2 cell, vec2 delta) {
    float g = skyHash(cell, 1024.);
    vec2 gradient = 4. * abs(fract(g + vec2(0., .25)) - .5) - 1.;
    float kernel = max(0., .5 - dot(delta, delta));
    kernel *= kernel;
    return kernel * kernel * dot(normalize(gradient), delta);
}

float domeCloudField(vec2 uv) {
    float footprint = max(length(dFdx(uv)), length(dFdy(uv)));
    // Stagger vertices on an equilateral lattice so the silhouette has
    // no preferred horizontal or vertical direction.
    const float skew = .3660254038;
    const float unskew = .2113248654;
    vec2 cell = floor(uv + (uv.x + uv.y) * skew);
    vec2 p = uv - cell + (cell.x + cell.y) * unskew;
    vec2 middle = p.x > p.y ? vec2(1, 0) : vec2(0, 1);
    float signal = cloudVertex(cell, p) + cloudVertex(cell + middle, p - middle + unskew)
                 + cloudVertex(cell + 1., p - 1. + 2. * unskew);
    return mix(clamp(.5 + 35. * signal, 0., 1.), .5, smoothstep(.25, .75, footprint));
}

// Distance to the nearest billow centre. With bounded jitter in a disc of
// radius 1/4, the closest centre is always in the surrounding 3 x 3 cells.
// A fixed lattice yields the same silhouettes for all eyes and frame slots.
float domeBillows(vec2 uv) {
    vec2 tile = floor(uv);
    vec2 p = fract(uv) - .5;
    float distance2 = 1.;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(x, y);
            float u = skyHash(tile + offset, 1024.);
            vec2 center = 4. * abs(fract(u + vec2(0., .25)) - .5) - 1.;
            vec2 delta = p - offset - .25 * center;
            distance2 = min(distance2, dot(delta, delta));
        }
    }
    // The average half squared distance over a unit cell is 1/12
    // before jitter. Converge to the mean for subpixel octaves.
    float width = max(length(dFdx(uv)), length(dFdy(uv)));
    return mix(.5 * distance2, 1. / 12., smoothstep(.25, .75, width));
}

vec3 domeClouds(vec3 incoming, vec2 uv, SkyDetail d, vec4 cloud, vec4 sunTint,
                vec4 shape, float coverage, float cutoff, float sunCosine) {
    float height = d.highCloud.w;
    if (coverage <= 0. && height <= 0.) return incoming;
    vec2 center = uv - .5;
    float radius2 = dot(center, center);
    vec2 base = uv * (100. / cloud.w);
    float cells = domeCloudField(base);
    float detail = 0.;
    if (d.effects.w > .5 && shape.x > 0.) {
        vec2 q = uv * (100. / sunTint.w);
        float grain = domeBillows(q);
        if (d.effects.w > 1.5)
            grain = (4. * grain + 2. * domeBillows(q * 2.) + domeBillows(q * 4.)) / 7.;
        detail = (.7 - grain) * (shape.x * 100. / 14.);
    }
    float envelope = 2. * (1. - d.haze.w) * (2. * radius2 * (5. - height) - (1. - height));
    float bank = height > 0. ? clamp(envelope, 0., 1.) * d.incident.w : 0.;
    float edge = 10. * bank * max(0., cells + detail);
    float body = 0.;
    if (coverage > 0.) {
        float field = mix(.5, cells, shape.y);
        float column = (field + coverage - 1.) / coverage;
        body = clamp(column + detail, 0., 1.);
    }
    // The two columns add at their intersection. Keep the unbounded
    // derivative for edge coverage, but cap the lit fraction of the rim.
    float mass = edge + body;
    float aa = max(1.e-5, .5 * fwidth(mass) * max(1., d.layers.y));
    float opacity = mass > 0. ? smoothstep(cutoff - aa, cutoff + aa, mass) : 0.;
    float phase = pow(clamp(.5 + .5 * sunCosine, 0., 1.), max(1., d.highlight.a));
    float through = max(0., 1. - mass) * exp(-shape.z * max(0., coverage - 1.));
    float direct = phase * through * d.cloud.a;
    vec3 radiance = d.cloud.rgb * cloud.rgb + direct * d.highlight.rgb * sunTint.rgb;
    return mix(incoming, radiance, opacity);
}

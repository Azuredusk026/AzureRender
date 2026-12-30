// All input radiance and colour filters are linear. Longitude is periodic.
// The sphere projection preserves angular density around the horizon. Use
// explicit gradients so crossing the longitude seam never selects a coarse mip.
vec2 skyDisc(vec3 ray) {
    return .5 + .5 * ray.xz / max(.5, 1. + ray.y);
}
vec2 skyRing(vec3 ray, float elevation) {
    float longitude = atan(ray.z, abs(ray.x) + abs(ray.z) > 0. ? ray.x : 1.);
    return vec2(longitude, elevation) / skyTau;
}
float skyRingSample(sampler2D field, vec2 ring, float repeats, float footprint, vec2 offset) {
    float tiles = max(1., round(repeats));
    float gradient = max(1.e-7, footprint * tiles);
    return textureGrad(field, ring * tiles + offset, vec2(gradient, 0), vec2(0, gradient)).r;
}

vec3 skyFilter(vec3 radiance, vec4 colorFilter, float offset) {
    vec3 filtered = radiance * colorFilter.rgb;
    float grey = dot(filtered, vec3(.2126, .7152, .0722));
    return max(mix(vec3(grey), filtered, colorFilter.w) + offset, vec3(0));
}

vec3 mappedStars(sampler2D stars, sampler2D field, sampler2D dust, sampler2D variation, vec2 uv,
                 vec3 starColor, vec4 low, vec3 middle, vec3 high, float tier) {
    vec3 radiance = texture(stars, uv).r * starColor;
    if (low.w > 0. && tier > .5) {
        float placement = texture(field, uv).r;
        float grain = texture(dust, uv).r;
        float phase = tier > 1.5 ? texture(variation, uv).r : .5;
        vec3 tint = mix(mix(low.rgb, middle, min(1., 2. * phase)), high, max(0., 2. * phase - 1.));
        radiance += low.w * tint * placement * (grain + phase / skyTau);
    }
    return radiance;
}

// Independent extinction for high strata, the distant horizon bank and the
// cumulus body. Coverage is optical mass, and can exceed a single layer.
vec3 mappedCumulus(sampler2D noiseMap, vec3 incoming, SkyDetail d, vec2 uv, float altitude,
                   float footprint, float coverage, vec4 cloud, vec4 sunTint, vec4 shape,
                   vec3 sun, float forward, bool hasNoise) {
    float bankHeight = d.highCloud.w;
    if (!hasNoise || (coverage == 0. && bankHeight == 0.)) return incoming;
    float scale = 360. / cloud.w;
    float shapeMap = skyRingSample(noiseMap, uv, scale, footprint, vec2(.5));
    float detail = shapeMap;
    if (d.effects.w > .5 && shape.x > 0.) {
        detail = skyRingSample(noiseMap, uv, scale * sunTint.w, footprint, vec2(.25, .75));
    }
    float density = mix(shapeMap, detail, shape.x);
    // Dome elevation is a sine. Clouds rise above, and taper off below,
    // the apparent horizon. Cohesion controls separation of the billows.
    float aa = max(footprint * skyTau, 1.e-5) * max(d.layers.y, 1.);
    float crest = cloudCrest(uv.x, max(1., round(2. * scale)), 3.2);
    float top = bankHeight * mix(.125, (.08 + .12 * crest + .09 * (density - .5)), d.haze.w);
    float shelf = skyCoverage(altitude - top, aa + abs(dFdx(top)) + abs(dFdy(top)));
    float tail = smoothstep(-max(.001, bankHeight * .25), 0., altitude);
    float bank = bankHeight > 0. ? shelf * tail * d.incident.w : 0.;
    float edgeWidth = max(fwidth(density), mix(.16, .025, shape.y));
    float edge = (1. - coverage) * shape.y;
    float mass = coverage * smoothstep(edge - edgeWidth, edge + edgeWidth, density);
    float transmission = exp(-shape.z * (mass + bank));
    float opticalDepth = clamp(density + bank * (top - altitude) / max(bankHeight, .001), 0., 1.);
    float diffuse = max(0., sun.y) * (1. - opticalDepth) / 3.14159265;
    float direct = mix(diffuse, 1., forward) * exp(-opticalDepth) * d.cloud.a;
    vec3 scattering = d.cloud.rgb * cloud.rgb + direct * d.highlight.rgb * sunTint.rgb;
    return mix(scattering, incoming, transmission);
}

// Angular distance to a light through fog, with an independent vertical
// scale. Using ray differences avoids an unstable acos near the emitter.
float skyFogPhase(vec3 delta, float falloff, float squish) {
    delta.y *= sqrt(squish);
    return pow(max(0., 1. - .5 * dot(delta, delta)), falloff);
}

// The far edge of the fog volume is finite. Integrate the four authored
// intervals along the ray. A lookup at a single projected end point would
// turn distance ramp boundaries into horizontal bands in a sky camera.
vec3 mappedSkyFog(sampler2D noiseMap, vec3 radiance, vec2 ring, float altitude, float footprint,
                  vec4 stops, vec4 colors[5], vec4 settings, vec3 variation, vec3 flare) {
    float extinction = settings.x * settings.y;
    if (extinction <= 0.) return radiance;
    float fluctuation = 0.;
    if (variation.x > 0.) {
        float n = skyRingSample(noiseMap, ring, variation.y, footprint, vec2(.5));
        fluctuation = (n * 2. - 1.) * variation.x;
    }
    // Two-point Gauss quadrature per interval, in world distance.
    const vec2 t = vec2(.2113248654, .7886751346);
    vec2 ramp = mix(t, t * t * (3. - 2. * t), settings.w);
    float falloff = max(0., altitude) / (settings.z * stops.x);
    vec3 scatter = vec3(0);
    float transmission = 1.;
    float start = 0.;
    for (int i = 0; i < 4; ++i) {
        float width = stops[i] - start;
        vec2 distanceToEye = start + t * width;
        vec2 profile = exp(-distanceToEye * falloff);
        profile *= 1. + fluctuation * smoothstep(vec2(0), vec2(variation.z), distanceToEye);
        vec4 left = mix(colors[i], colors[i + 1], ramp.x);
        vec4 right = mix(colors[i], colors[i + 1], ramp.y);
        vec2 mass = profile * vec2(left.a, right.a);
        float total = mass.x + mass.y;
        vec3 source = (mass.x * left.rgb + mass.y * right.rgb) / max(1.e-8, total);
        float through = exp(-extinction * (width / stops.w) * .5 * total);
        scatter += transmission * (1. - through) * (source + flare);
        transmission *= through;
        start = stops[i];
    }
    return radiance * transmission + scatter;
}

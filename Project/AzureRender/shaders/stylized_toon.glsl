// Linear-light evaluation. Callers own descriptors, visibility and framebuffer writes.
struct ToonBands {
    vec4 first, second, third;
    vec3 border, blur, receive, borderTint, maskScale, maskBias;
    float strength, environment, borderRange, minLight, maxLight, unlit, mainStrength;
};

struct ToonEdge {
    vec4 rim, indirectRim, shade, transmission;
    float border, blur, power, directionality, range, indirectRange, indirectBorder, indirectBlur;
    float lighting, shadowMask, tint, shadeBorder, shadeBlur, shadePower;
    float backBorder, backBlur, backPower, backReceive, backTint, backView, backNormal;
};

struct ToonResponse {
    int matcapBlend;
    bool postAO, applySpecular, applyReflection;
    float matcapLighting, matcapTint, backfaceShadow, aaStrength;
};

struct ToonSurface {
    vec3 albedo, normal, geometricNormal, view;
    vec3 borderMask;
    float shadeMask;
    vec4 matcap, reflection;
    ToonResponse response;
    bool specularToon;
    float smoothness, specularBorder, specularBlur;
};

struct ToonLight {
    vec3 direction, direct, sky, ground, reflection;
    float visibility, directionDelta;
};

struct ToonResult {
    vec3 color, bands, diffuse, rim, backlight, specular, directSpecular, environment;
};

// Centered coverage uses a negative sentinel. An explicit strength widens
// the interval from its lower endpoint. Apply post-band AO before clamping.
float toonCoverage(float x, float border, float blur, float extension, float mask, float aa) {
    if (aa < 0.0) {
        float value = x + extension;
        float width = max(blur + extension, fwidth(value));
        if (width <= 1e-7) return step(border, value);
        return clamp((value - border) / width + 0.5, 0.0, 1.0);
    }
    float lo = clamp(border - 0.5 * blur - extension, 0.0, 1.0);
    float hi = clamp(border + 0.5 * blur, 0.0, 1.0);
    float width = min(1.0, hi - lo + aa * fwidth(x));
    float coverage = width > 1e-7 ? (x - lo) / width : step(lo, x);
    return clamp(coverage * mask, 0.0, 1.0);
}

float toonCut(float x, float border, float blur, float aa) {
    return toonCoverage(x, border, blur, 0.0, 1.0, aa);
}

vec3 toonUnit(vec3 direction) {
    return direction * inversesqrt(max(dot(direction, direction), 1e-12));
}

// Linear working-space weights for the source toon model. Probe lookup
// follows the signed SH gradient and excludes additional lamps.
vec3 toonMainMoment(vec3 direction, vec3 direct) {
    return direction * dot(direct, vec3(.0396819152, .458021790, .00609653955));
}

vec3 toonProbeAxis(vec3 mainMoment, vec3 gradient) {
    vec3 axis = mainMoment + gradient;
    return dot(axis, axis) < 1e-6 ? vec3(0.0) : toonUnit(axis);
}

vec3 toonBandAxis(vec3 mainMoment, vec3 gradient, vec3 lamps, vec3 fallback) {
    gradient.y = abs(gradient.y);
    vec3 axis = mainMoment + gradient + lamps;
    return dot(axis, axis) > 1e-12 ? toonUnit(axis) : fallback;
}

vec4 toonBandCoverage(ToonBands b, ToonSurface s, float halfLambert, float visibility) {
    vec3 mask = clamp(s.borderMask * b.maskScale + b.maskBias, 0.0, 1.0);
    vec3 received = mix(vec3(1.0), vec3(visibility), b.receive);
    vec3 v = halfLambert * (s.response.postAO ? vec3(1.0) : mask) * received;
    vec3 weight = s.response.postAO ? mask : vec3(1.0);
    float aa = s.response.aaStrength;
    if (aa < 0.0 && s.response.postAO) aa = 1.0;
    vec4 cuts = vec4(
        toonCoverage(v.x, b.border.x, b.blur.x, 0.0, weight.x, aa),
        toonCoverage(v.y, b.border.y, b.blur.y, 0.0, weight.y, aa),
        toonCoverage(v.z, b.border.z, b.blur.z, 0.0, weight.z, aa),
        toonCoverage(v.x, b.border.x, b.blur.x, b.borderRange, weight.x, aa));
    return cuts * (1.0 - s.response.backfaceShadow);
}

vec3 toonShadowColor(ToonBands b, vec3 cuts, vec3 light, vec3 indirect, float borderWeight, vec3 albedo) {
    vec3 tint = mix(vec3(1.0), b.first.rgb, b.first.a);
    tint = mix(tint, b.second.rgb, (1.0 - cuts.y) * b.second.a);
    tint = mix(tint, b.third.rgb, (1.0 - cuts.z) * b.third.a);
    tint *= mix(vec3(1.0), albedo, b.mainStrength);
    vec3 shaded = mix(tint * light, vec3(1.0), clamp(indirect, 0.0, 1.0) * b.environment);
    return mix(min(shaded, light), light, b.borderTint * borderWeight);
}

float toonDirectional(float cosine, float extent) {
    return clamp((cosine + extent) / (1.0 + extent), 0.0, 1.0);
}

vec3 toonRim(ToonEdge e, ToonSurface s, vec3 light, float facing, float ndl, float lit) {
    float fresnel = pow(facing, e.power);
    float direct = mix(1.0, toonDirectional(ndl, e.range), e.directionality);
    float indirect = toonDirectional(1.0 - ndl, e.indirectRange) * e.directionality;
    float a = toonCut(fresnel * direct, e.border, e.blur, s.response.aaStrength);
    float b = toonCut(fresnel * indirect, e.indirectBorder, e.indirectBlur, s.response.aaStrength);
    vec3 tint = mix(vec3(1.0), s.albedo, e.tint);
    vec3 energy = mix(vec3(1.0), light, e.lighting) * mix(1.0, lit, e.shadowMask);
    return energy * (tint * e.rim.rgb * e.rim.a * a + e.indirectRim.rgb * e.indirectRim.a * b);
}

// A direct shadow only occludes the original light direction. As the
// dominant ambient lobe turns away, reduce its share of the shadow.
float toonReceiverVisibility(ToonLight l) {
    return clamp(l.visibility + l.directionDelta, 0.0, 1.0);
}

vec3 toonBacklight(ToonEdge e, ToonSurface s, ToonLight l, vec3 light) {
    vec3 transmission = toonUnit(l.direction - s.view * e.backView);
    vec3 n = mix(s.geometricNormal, s.normal, e.backNormal);
    float incidence = clamp(dot(n, transmission) * 0.5 + 0.5, 0.0, 1.0);
    incidence *= mix(1.0, toonReceiverVisibility(l), e.backReceive);
    float band = toonCut(incidence, e.backBorder, e.backBlur, s.response.aaStrength);
    float gain = pow(clamp(0.5 - 0.5 * dot(s.view, l.direction), 0.0, 1.0), e.backPower);
    vec3 tint = mix(vec3(1.0), s.albedo, e.backTint);
    return e.transmission.rgb * e.transmission.a * tint * light * (band * gain);
}

vec3 toonMatcap(vec3 base, ToonSurface s, vec3 light) {
    vec4 cap = s.matcap;
    int mode = s.response.matcapBlend;
    cap.rgb = mix(cap.rgb, cap.rgb * light, s.response.matcapLighting);
    cap.rgb = mix(cap.rgb, cap.rgb * s.albedo, s.response.matcapTint);
    vec3 blended = cap.rgb;
    if (mode == 1) blended = base + cap.rgb;
    if (mode == 2) blended = base + (1.0 - base) * cap.rgb;
    if (mode == 3) blended = base * cap.rgb;
    return mix(base, blended, cap.a);
}

vec3 toonDirectSpecular(ToonSurface s, ToonLight l, vec3 light) {
    vec3 halfVector = toonUnit(l.direction + s.view);
    float nh = clamp(dot(halfVector, s.normal), 0.0, 1.0);
    if (s.specularToon) {
        // The authored threshold acts on the roughness lobe itself. Do
        // not fold a second Lambert term into this independent colour band.
        float roughness = max(1e-4, (1.0 - s.smoothness) * (1.0 - s.smoothness));
        float band = toonCut(pow(nh, 1.0 / roughness), s.specularBorder, s.specularBlur, s.response.aaStrength);
        return light * band;
    }
    float lobe = pow(nh, exp2(1.0 + 9.0 * s.smoothness));
    return l.direct * (l.visibility * lobe * max(dot(s.normal, l.direction), 0.0));
}

ToonResult evaluateStylizedToon(ToonBands b, ToonEdge e, ToonSurface s, ToonLight l) {
    ToonResult result;
    vec3 bounded = clamp(l.direct + l.sky, b.minLight, b.maxLight);
    vec3 light = mix(bounded, vec3(1.0), b.unlit);
    float ndl = clamp(0.5 + 0.5 * dot(s.normal, l.direction), 0.0, 1.0);
    vec4 cuts = toonBandCoverage(b, s, ndl, toonReceiverVisibility(l));
    result.bands = cuts.xyz;
    vec3 shadow = toonShadowColor(b, result.bands, light, l.ground, cuts.w, s.albedo);
    float lit = mix(1.0, result.bands.x, b.strength);
    result.diffuse = s.albedo * min(mix(shadow, light, lit), vec3(b.maxLight));
    light = min(light, vec3(b.maxLight));

    float facing = clamp(1.0 - abs(dot(s.view, s.normal)), 0.0, 1.0);
    float shade = toonCut(pow(facing, e.shadePower), e.shadeBorder, e.shadeBlur, s.response.aaStrength);
    result.diffuse *= mix(vec3(1.0), e.shade.rgb, shade * e.shade.a * s.shadeMask);
    result.backlight = toonBacklight(e, s, l, light);
    result.rim = toonRim(e, s, light, facing, ndl, lit);
    vec3 reflectionTint = s.reflection.rgb * s.reflection.a;
    result.directSpecular = s.response.applySpecular ? toonDirectSpecular(s, l, light) * reflectionTint : vec3(0);
    vec3 fresnel = l.reflection * mix(0.04, 1.0, pow(facing, 5.0));
    result.environment = s.response.applyReflection ? fresnel * reflectionTint : vec3(0);
    result.specular = result.directSpecular + result.environment;
    vec3 color = toonMatcap(result.diffuse + result.backlight + result.specular, s, light);
    result.color = min(color + result.rim, vec3(b.maxLight));
    return result;
}

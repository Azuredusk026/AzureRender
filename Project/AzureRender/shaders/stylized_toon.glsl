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

struct ToonSurface {
    vec3 albedo, normal, geometricNormal, view;
    vec3 borderMask;
    float shadeMask;
    vec4 matcap, reflection;
    int matcapBlend;
    bool specularToon;
    float smoothness, specularBorder, specularBlur;
};

struct ToonLight {
    vec3 direction, direct, sky, ground, reflection;
    float visibility;
};

struct ToonResult {
    vec3 color, bands, diffuse, rim, backlight, specular;
};

// A step with one fragment footprint of analytic coverage when blur is zero.
// A constant input, even at the exact threshold, has no partial coverage.
float toonCut(float value, float border, float blur) {
    float width = max(blur, fwidth(value));
    if (width <= 1e-7) return step(border, value);
    return clamp((value - border) / width + 0.5, 0.0, 1.0);
}

vec3 toonUnit(vec3 direction) {
    return direction * inversesqrt(max(dot(direction, direction), 1e-12));
}

// The probe lobes follow the signed light field. Diffuse bands keep the
// vertical ambient contribution above the horizon even near a bright floor.
vec3 toonProbeAxis(vec3 direction, vec3 direct, vec3 gradient, bool upperHemisphere) {
    if (upperHemisphere) gradient.y = abs(gradient.y);
    vec3 weighted = direction * dot(direct, vec3(.2126, .7152, .0722)) + gradient;
    return dot(weighted, weighted) > 1e-6 ? toonUnit(weighted) : direction;
}

vec3 toonVisibility(ToonBands b, vec3 mask, float halfLambert, float visibility) {
    vec3 occlusion = clamp(mask * b.maskScale + b.maskBias, 0.0, 1.0);
    return halfLambert * occlusion * mix(vec3(1.0), vec3(visibility), b.receive);
}

vec3 toonShadowColor(ToonBands b, vec3 cuts, vec3 light, vec3 indirect, float borderWeight, vec3 albedo) {
    vec3 tint = mix(vec3(1.0), b.first.rgb, b.first.a);
    tint = mix(tint, b.second.rgb, (1.0 - cuts.y) * b.second.a);
    tint = mix(tint, b.third.rgb, (1.0 - cuts.z) * b.third.a);
    tint *= mix(vec3(1.0), albedo, b.mainStrength);
    vec3 shaded = mix(tint * light, vec3(1.0), clamp(indirect * b.environment, 0.0, 1.0));
    return mix(min(shaded, light), light, b.borderTint * borderWeight);
}

float toonDirectional(float cosine, float extent) {
    return clamp((cosine + extent) / (1.0 + extent), 0.0, 1.0);
}

vec3 toonRim(ToonEdge e, ToonSurface s, vec3 light, float facing, float ndl, float lit) {
    float fresnel = pow(facing, e.power);
    float direct = mix(1.0, toonDirectional(ndl, e.range), e.directionality);
    float indirect = toonDirectional(1.0 - ndl, e.indirectRange) * e.directionality;
    float a = toonCut(fresnel * direct, e.border, e.blur);
    float b = toonCut(fresnel * indirect, e.indirectBorder, e.indirectBlur);
    vec3 tint = mix(vec3(1.0), s.albedo, e.tint);
    vec3 energy = mix(vec3(1.0), light, e.lighting) * mix(1.0, lit, e.shadowMask);
    return energy * (tint * e.rim.rgb * e.rim.a * a + e.indirectRim.rgb * e.indirectRim.a * b);
}

vec3 toonBacklight(ToonEdge e, ToonSurface s, ToonLight l, vec3 light) {
    vec3 transmission = toonUnit(l.direction - s.view * e.backView);
    vec3 n = mix(s.geometricNormal, s.normal, e.backNormal);
    float incidence = clamp(dot(n, transmission) * 0.5 + 0.5, 0.0, 1.0);
    incidence *= mix(1.0, l.visibility, e.backReceive);
    float band = toonCut(incidence, e.backBorder, e.backBlur);
    float gain = pow(clamp(0.5 - 0.5 * dot(s.view, l.direction), 0.0, 1.0), e.backPower);
    vec3 tint = mix(vec3(1.0), s.albedo, e.backTint);
    return e.transmission.rgb * e.transmission.a * tint * light * (band * gain);
}

vec3 toonMatcap(vec3 base, vec4 cap, int mode) {
    vec3 blended = cap.rgb;
    if (mode == 1) blended = base + cap.rgb;
    if (mode == 2) blended = base + (1.0 - base) * cap.rgb;
    if (mode == 3) blended = base * cap.rgb;
    return mix(base, blended, cap.a);
}

vec3 toonReflection(ToonSurface s, ToonLight l, float facing) {
    vec3 h = toonUnit(l.direction + s.view);
    float highlight = max(dot(h, s.normal), 0.0);
    float lobe = pow(highlight, exp2(1.0 + 9.0 * s.smoothness));
    float specular = s.specularToon ? toonCut(lobe, s.specularBorder, s.specularBlur) : lobe;
    vec3 direct = l.direct * l.visibility * specular * max(dot(s.normal, l.direction), 0.0);
    vec3 reflected = l.reflection * mix(0.04, 1.0, pow(facing, 5.0));
    return (direct + reflected) * s.reflection.rgb * s.reflection.a;
}

ToonResult evaluateStylizedToon(ToonBands b, ToonEdge e, ToonSurface s, ToonLight l) {
    ToonResult result;
    vec3 light = clamp(mix(l.direct + l.sky, vec3(1.0), b.unlit), b.minLight, b.maxLight);
    float ndl = clamp(0.5 + 0.5 * dot(s.normal, l.direction), 0.0, 1.0);
    vec3 v = toonVisibility(b, s.borderMask, ndl, l.visibility);
    result.bands = vec3(toonCut(v.x, b.border.x, b.blur.x),
                        toonCut(v.y, b.border.y, b.blur.y),
                        toonCut(v.z, b.border.z, b.blur.z));
    float border = toonCut(v.x + b.borderRange, b.border.x, b.blur.x + b.borderRange);
    vec3 shadow = toonShadowColor(b, result.bands, light, l.ground, border, s.albedo);
    float lit = mix(1.0, result.bands.x, b.strength);
    result.diffuse = s.albedo * mix(shadow, light, lit);

    float facing = clamp(1.0 - abs(dot(s.view, s.normal)), 0.0, 1.0);
    float shade = toonCut(pow(facing, e.shadePower), e.shadeBorder, e.shadeBlur);
    result.diffuse *= mix(vec3(1.0), e.shade.rgb, shade * e.shade.a * s.shadeMask);
    result.backlight = toonBacklight(e, s, l, light);
    result.rim = toonRim(e, s, light, facing, ndl, lit);
    result.specular = toonReflection(s, l, facing);
    vec3 color = toonMatcap(result.diffuse + result.backlight + result.specular, s.matcap, s.matcapBlend);
    result.color = min(color + result.rim, vec3(b.maxLight));
    return result;
}

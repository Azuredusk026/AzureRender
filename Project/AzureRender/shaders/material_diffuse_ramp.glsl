vec3 sampleToonRamp(float coordinate) {
    vec2 atlasSize = vec2(textureSize(AZ_TEX_TOON_RAMP, 0));
    float minimumU = 0.5 / atlasSize.x;
    float maximumU = 1.0 - minimumU;
    float row = float(min(AZURE_MATERIAL_CLASS, 9U));
    vec2 uv = vec2(mix(minimumU, maximumU, clamp(coordinate, 0.0, 1.0)), (row + 0.5) / atlasSize.y);
    return texture(AZ_TEX_TOON_RAMP, uv).rgb;
}

vec3 materialDiffuseRamp(float coordinate) {
    if (materialFeatureEnabled(8192U) > .5) {
        float width = float(textureSize(AZ_TEX_STYLE_MASK, 0).x);
        return textureLod(AZ_TEX_STYLE_MASK, vec2((clamp(coordinate, 0, 1) * (width - 1) + .5) / width, .5), 0)
            .rgb;
    }
    return sampleToonRamp(coordinate);
}

vec4 materialDiffuseRampRgba(float coordinate) {
    if (materialFeatureEnabled(8192U) > .5) {
        float width = float(textureSize(AZ_TEX_STYLE_MASK, 0).x);
        return textureLod(AZ_TEX_STYLE_MASK, vec2((clamp(coordinate, 0, 1) * (width - 1) + .5) / width, .5), 0);
    }
    return vec4(materialDiffuseRamp(coordinate), 1);
}

vec3 materialNprLitAlbedo(vec3 base, vec3 normal, vec3 view) {
    uint profileIndex = material.materialPadding >> 1U;
    vec4 tint = materialSurfaceProfiles.profiles[profileIndex].rows[2];
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    vec2 maskPolicy = materialSurfaceProfiles.profiles[profileIndex].rows[6].yz;
    if (maskPolicy.x > .5) {
        vec2 mask = azureSamplePrimaryUv(AZ_TEX_STYLE_MASK, textureCoordinate).rg;
        vec3 geometry = normalize(worldNormal) * (gl_FrontFacing ? 1.0 : -1.0);
        float maskInfluence = mix(maskPolicy.y, 1.0, mask.g) * mask.r;
        float weight = clamp(tint.w * (1.0 - clamp(dot(geometry, view), 0.0, 1.0)) * maskInfluence, 0.0, 1.0);
        return base * mix(vec3(1), tint.rgb, weight);
    }
#endif
    return characterDiffuseViewTint(base, normal, view, tint);
}
CharacterDiffuseResponse materialNprDiffuseResponse(vec4 base, float metallic, vec4 ramp, float baseAo,
                                                    float visibility, float mainShadow, vec3 normal, vec3 view) {
    PackedMaterialSurfaceProfile profile = materialSurfaceProfiles.profiles[material.materialPadding >> 1U];
    vec4 parameters = profile.rows[0];
    vec2 mask = parameters.y > 1.5  ? vec2(1, 0)
                : parameters.y > .5 ? textureLod(AZ_TEX_STYLE_MASK, textureCoordinate, 0).gb
                                    : vec2(0);
    vec3 shadow =
        materialFeatureEnabled(4096U) > .5 ? sampleShadowColorLut(AZ_TEX_SHADOW_COLOR_LUT, base.rgb) : base.rgb;
    if (abs(profile.rows[6].x) > 1e-6) shadow = characterDiffuseSaturation(shadow, profile.rows[6].x + 1.0);
    vec3 shadowNormal = profile.rows[3].z > .5 && profile.rows[3].z < 1.5 ? normalize(worldNormal) : normal;
    float characterVisibility =
        materialCharacterVisibility(uint(profile.rows[3].x), shadowNormal, visibility, mainShadow);
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    if (profile.rows[1].w > .5) {
        CharacterDiffuseResponse masks =
            characterDiffuseResponse(materialNprLitAlbedo(base.rgb, normal, view), shadow, metallic, parameters.x,
                                     ramp, baseAo, mask, dot(normal, view), characterVisibility, visibility);
        float viewAlpha =
            profile.rows[1].w > 1.5
                ? smoothstep(.25, 1.0, dot(normal, -azureView.cameraForward.xyz))
                : textureLod(AZ_TEX_STYLE_MASK,
                             vec2(specularRampDot(normal, -azureView.cameraForward.xyz) * .5 + .5, .5), 0)
                      .a;
        float colorAo = masks.aoMask * viewAlpha;
        CharacterDiffuseResponse color = characterDiffuseWeightedResponse(
            materialNprLitAlbedo(base.rgb, normal, view), shadow, metallic, parameters.x, ramp, masks.litMask,
            colorAo, clamp(colorAo + ramp.a, 0, 1), visibility);
        return CharacterDiffuseResponse(color.color, masks.litMask, masks.aoMask);
    }
#endif
    return characterDiffuseResponse(materialNprLitAlbedo(base.rgb, normal, view), shadow, metallic, parameters.x,
                                    ramp, baseAo, mask, dot(normal, view), characterVisibility, visibility);
}
vec3 materialNprDiffuse(vec4 base, float metallic, vec4 ramp, float baseAo, float visibility, float mainShadow,
                        vec3 normal, vec3 view) {
    return materialNprDiffuseResponse(base, metallic, ramp, baseAo, visibility, mainShadow, normal, view).color;
}

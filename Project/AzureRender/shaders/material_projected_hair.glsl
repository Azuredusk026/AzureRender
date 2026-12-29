// Packed normal z is reconstructed before the authored xy scale.
vec3 projectedHairNormal(vec2 encoded, float scale, float tangentSign) {
    return characterProjectedHairNormal(encoded, scale, worldNormal,
                                        vec4(worldTangent.xyz, worldTangent.w * tangentSign));
}

// Gradients are prepared before nonuniform light selection and coverage exits.
vec2 projectedHairUvDx, projectedHairUvDy;
vec3 projectedHairNormalDx, projectedHairNormalDy, projectedHairPositionDx, projectedHairPositionDy;
vec4 projectedHairTangentDx, projectedHairTangentDy;
struct ProjectedHairIncident {
    vec3 radiance;
    vec4 response;
    vec4 mainRadiance;
    float specularScale;
    float ambientOcclusion;
    float characterVisibility;
};
CharacterProjectedHairEnergy projectedHairSample(vec3 view, vec3 light, bool directional, bool evaluateLine,
                                                 vec2 uv, vec2 screenOffset, bool integrated,
                                                 ProjectedHairIncident incident, out vec2 line) {
    ProjectedHairProfile p = loadProjectedHairSurfaceProfile(material.materialPadding >> 1U);
    vec4 parameters = integrated
                          ? textureGrad(AZ_TEX_FACE_SDF, uv, projectedHairUvDx * .25, projectedHairUvDy * .25)
                          : sampleProjectedHairPrimaryMip(AZ_TEX_FACE_SDF, uv, 2);
    vec4 packedNormals = integrated
                             ? textureGrad(AZ_TEX_HAIR_DATA, uv, projectedHairUvDx * .25, projectedHairUvDy * .25)
                             : sampleProjectedHairPrimaryMip(AZ_TEX_HAIR_DATA, uv, 1);
    vec3 basisNormal = worldNormal;
    vec4 basisTangent = worldTangent;
    if (integrated) {
        basisNormal += projectedHairNormalDx * screenOffset.x + projectedHairNormalDy * screenOffset.y;
        basisTangent += projectedHairTangentDx * screenOffset.x + projectedHairTangentDy * screenOffset.y;
        vec3 position =
            worldPosition + projectedHairPositionDx * screenOffset.x + projectedHairPositionDy * screenOffset.y;
        view = characterProjectedSafeNormalize(azureView.cameraPosition.xyz - position, view);
    }
    vec4 tangent = vec4(basisTangent.xyz, basisTangent.w * p.objectY.w);
    vec3 normal = characterProjectedHairNormal(packedNormals.ba, p.edgeNormalDirection.y, basisNormal, tangent);
    mat3 frame = mat3(instanceFaceFrame);
    vec3 objectX = normalize(frame * p.objectX.xyz);
    vec3 objectY = normalize(frame * p.objectY.xyz);
    vec3 objectZ = normalize(frame * p.objectZ.xyz);
    // Scene directional lights use the material's explicit virtual adapter.
    vec4 adapter = materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[6];
    bool virtualLight = (uint(adapter.x) & 1u) != 0u;
    vec3 halfVector = virtualLight && directional
                          ? characterProjectedVirtualHalf(view, light, objectX, objectY, objectZ, adapter.y)
                          : characterProjectedSafeNormalize(view + light, normal);
    CharacterProjectedHairCoordinates coordinates = characterProjectedHairCoordinates(
        halfVector, normal, view, parameters, tangent, objectX, objectY, objectZ, p.shiftsIntensityRange.x,
        p.shiftsIntensityRange.y, p.shiftsIntensityRange.w, p.edgeNormalDirection.x, p.edgeNormalDirection.z);
    vec3 ramp = textureLod(AZ_TEX_MATCAP, coordinates.uv, 0.0).rgb;
    CharacterProjectedHairEnergy energy = characterProjectedHairEnergy(
        coordinates, ramp, parameters, p.shiftsIntensityRange.z, p.secondaryColor.rgb);
    line = vec2(1);
    PackedMaterialSurfaceProfile packed = materialSurfaceProfiles.profiles[material.materialPadding >> 1U];
    if (evaluateLine && packed.rows[8].z > .5) {
        vec4 uvTransform = packed.rows[9];
        vec2 lineUv = uv * uvTransform.xy + uvTransform.zw;
        float sampleValue =
            integrated ? textureGrad(AZ_TEX_SHADOW_COLOR_LUT, lineUv, projectedHairUvDx * uvTransform.xy * .25,
                                     projectedHairUvDy * uvTransform.xy * .25)
                             .r
                       : texture(AZ_TEX_SHADOW_COLOR_LUT, lineUv).r;
        vec3 strand = characterProjectedHairStrand(normal, tangent, parameters.r, objectX, objectY, objectZ,
                                                   p.edgeNormalDirection.z);
        line = characterProjectedHairLine(strand, normal, halfVector, uv.x, sampleValue, parameters.g, energy.q,
                                          packed.rows[7], packed.rows[8].xy);
    }
    if (virtualLight) {
        energy.primary *= adapter.z;
        energy.secondary *= adapter.z;
    }
    if (integrated && incident.response.x > .5) {
        vec3 surface =
            characterProjectedHairNormal(packedNormals.rg, p.edgeNormalDirection.w, basisNormal, tangent) *
            (gl_FrontFacing ? 1.0 : -1.0);
        float cosine = dot(surface, light);
        vec3 weight;
        if (incident.response.x > 2.5) {
            float ao = incident.ambientOcclusion * incident.characterVisibility, visibility = incident.response.w;
            vec4 diffuseRamp = textureLod(AZ_TEX_STYLE_MASK, vec2(cosine * .5 + .5, .5), 0);
            float viewAlpha =
                textureLod(AZ_TEX_STYLE_MASK, vec2(dot(surface, -azureView.cameraForward.xyz) * .5 + .5, .5), 0).a;
            float litMask = min(min(parameters.b, ao), diffuseRamp.a), aoMask = parameters.b * ao;
            CharacterDiffuseIllumination illumination = characterDiffuseIllumination(
                surface, incident.radiance, incident.mainRadiance, azureLighting.nprDirectionBias, azureLighting.nprGainFloor,
                azureLighting.nprComposition, azureLighting.nprAmbientColor.a,
                incident.ambientOcclusion * azureLighting.nprLightingParameters.z, litMask, visibility);
            float mask = mix(viewAlpha * aoMask, litMask, visibility);
            float scale =
                mix(materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[5].w, 1.0, mask) *
                (.5 + .5 * mask);
            weight = (illumination.ambient + illumination.direct) * (scale * material.featureParameters.y);
        } else {
            vec3 radiance = incident.radiance;
            if (incident.response.x > 1.5)
                radiance =
                    characterLocalLightRadiance(radiance, cosine, incident.response.yz, incident.response.w);
            weight = radiance * (max(cosine, 0.0) * incident.specularScale);
        }
        energy.primary *= weight;
        energy.secondary *= weight;
    }
    return energy;
}

CharacterProjectedHairEnergy projectedHairResponseWeighted(vec3 view, vec3 light, bool directional,
                                                           bool evaluateLine, ProjectedHairIncident incident,
                                                           out vec2 line) {
#if defined(AZURE_GEOMETRY_SAMPLES)
    if (!azureUniformMaterialFrame(projectedHairNormalDx, projectedHairNormalDy, projectedHairTangentDx.xyz,
                                   projectedHairTangentDy.xyz))
        return projectedHairSample(view, light, directional, evaluateLine, textureCoordinate, vec2(0), true,
                                   incident, line);
#else
    if (!azureHairPixelIntegral || (AZURE_MATERIAL_FEATURES & 8388608U) == 0U)
        return projectedHairSample(view, light, directional, evaluateLine, textureCoordinate, vec2(0), false,
                                   incident, line);
    bool temporalSamples = (AZURE_MATERIAL_FEATURES & 0x80000000U) != 0U;
    if (temporalSamples && !azureUniformMaterialFrame(projectedHairNormalDx, projectedHairNormalDy,
                                                      projectedHairTangentDx.xyz, projectedHairTangentDy.xyz))
        return projectedHairSample(view, light, directional, evaluateLine, textureCoordinate, vec2(0), true,
                                   incident, line);
#endif
    CharacterProjectedHairEnergy total = CharacterProjectedHairEnergy(vec3(0), vec3(0), vec3(0));
    vec2 lineMoments = vec2(0);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec2 offset = (vec2(x, y) + .5) * .25 - .5;
#if defined(AZURE_GEOMETRY_SAMPLES)
            // Integrate a constant material frame around the pixel center;
            // geometry coverage remains the responsibility of each real sample.
            offset -= gl_SamplePosition - vec2(.5);
#else
            if ((AZURE_MATERIAL_FEATURES & 0x80000000U) != 0U)
                offset += vec2(azureView.cameraRight.w, azureView.cameraUp.w);
#endif
            vec2 uv = textureCoordinate + projectedHairUvDx * offset.x + projectedHairUvDy * offset.y;
            vec2 modulation;
            CharacterProjectedHairEnergy contribution = projectedHairSample(
                view, light, directional, evaluateLine, uv, offset, true, incident, modulation);
            total.q += contribution.q;
            total.primary += contribution.primary;
            total.secondary += contribution.secondary;
            lineMoments += vec2(modulation.x, modulation.x * modulation.y);
        }
    // The diffuse stripe is a linear RGB/luminance operator. Preserve its
    // joint gain/saturation moments rather than multiplying their means.
    line = vec2(lineMoments.x * .0625, abs(lineMoments.x) > 1e-8 ? lineMoments.y / lineMoments.x : 1);
    total.q *= .0625;
    total.primary *= .0625;
    total.secondary *= .0625;
    return total;
}

CharacterProjectedHairEnergy projectedHairResponse(vec3 view, vec3 light, bool directional, bool evaluateLine,
                                                   out vec2 line) {
    return projectedHairResponseWeighted(view, light, directional, evaluateLine,
                                         ProjectedHairIncident(vec3(1), vec4(0), vec4(0), 1, 1, 1), line);
}

CharacterProjectedHairEnergy projectedHairDirect(vec3 view, vec3 light, bool directional) {
    vec2 line;
    return projectedHairResponse(view, light, directional, false, line);
}

CharacterDiffuseResponse projectedHairDiffuseResponse(vec3 base, vec3 normal, vec3 light, float ao,
                                                      float visibility, out float viewAlpha) {
    PackedMaterialSurfaceProfile profile = materialSurfaceProfiles.profiles[material.materialPadding >> 1U];
    vec4 ramp = textureLod(AZ_TEX_STYLE_MASK, vec2(dot(normal, light) * .5 + .5, .5), 0.0);
    viewAlpha = textureLod(AZ_TEX_STYLE_MASK, vec2(dot(normal, -azureView.cameraForward.xyz) * .5 + .5, .5), 0.0).a;
    float characterVisibility =
#if defined(AZURE_GEOMETRY_SAMPLES)
        true
#else
        azureHairPixelIntegral && (AZURE_MATERIAL_FEATURES & 0x80800000U) == 0x80800000U
#endif
            ? textureGrad(AZ_TEX_FACE_SDF, textureCoordinate, projectedHairUvDx * .25, projectedHairUvDy * .25).b
            : sampleProjectedHairPrimaryMip(AZ_TEX_FACE_SDF, textureCoordinate, 2).b;
    float litMask = min(min(characterVisibility, ao), ramp.a), aoMask = characterVisibility * ao;
    vec3 shadow = characterDiffuseSaturation(base * profile.rows[10].w, profile.rows[11].w);
    CharacterDiffuseResponse response =
        characterDiffuseWeightedResponse(base, shadow, 0.0, profile.rows[5].w, ramp, litMask, aoMask,
                                         clamp(viewAlpha * aoMask + ramp.a, 0.0, 1.0), visibility);
    response.color *= profile.rows[3].w / .96;
    return response;
}

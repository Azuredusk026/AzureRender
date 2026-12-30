#include "stylized_toon.glsl"

// Descriptor/scene adapter. Row and texture ownership is defined in StylizedToonMaterial.hpp.
ToonBands azureToonBands(PackedMaterialSurfaceProfile p) {
    return ToonBands(p.rows[0], p.rows[1], p.rows[2], p.rows[3].xyz, p.rows[4].xyz,
        p.rows[5].xyz, p.rows[6].rgb, p.rows[7].xyz, p.rows[8].xyz, p.rows[5].w,
        p.rows[7].w, p.rows[3].w, p.rows[21].y, p.rows[21].z, p.rows[8].w,
        float((uint(p.rows[18].w) >> 10u) & 8191u) / 4096.0);
}

ToonEdge azureToonEdge(PackedMaterialSurfaceProfile p, uint flags, uint backfaceMasks) {
    vec4 rim = (flags & 128u) != 0u ? azureSamplePrimaryUv(AZ_TEX_FACE_SDF, textureCoordinate) : vec4(1);
    vec4 back = (flags & 64u) != 0u ? azureSamplePrimaryUv(AZ_TEX_HAIR_DATA, textureCoordinate) : vec4(1);
    if ((backfaceMasks & 2u) != 0u) rim.a = 0.0;
    if ((backfaceMasks & 4u) != 0u) back.a = 0.0;
    return ToonEdge(p.rows[9] * rim, p.rows[10] * rim, p.rows[20], p.rows[14] * back,
        p.rows[11].z, p.rows[11].w, p.rows[12].w, p.rows[11].y, p.rows[11].x,
        p.rows[12].x, p.rows[12].y, p.rows[12].z, p.rows[13].x, p.rows[13].y, p.rows[13].z,
        p.rows[21].w, p.rows[6].w, p.rows[13].w, p.rows[15].x, p.rows[15].y, p.rows[15].z,
        p.rows[15].w, p.rows[19].x, p.rows[19].y, p.rows[19].z);
}

// See packToonResponse and StylizedToon::lightingWord.
ToonResponse azureToonResponse(uint word, uint flags, bool front, uint lighting) {
    uint coverage = lighting >> 3u;
    float aa = coverage == 0u ? -1.0 : float(coverage - 1u) / 65535.0;
    vec3 factors = vec3((uvec3(word) >> uvec3(3u, 10u, 17u)) & uvec3(127u)) / 127.0;
    return ToonResponse(int(word & 3u), (word & 4u) != 0u,
                        (flags & (1u << 23u)) == 0u, (flags & 2u) == 0u,
                        factors.x, factors.y, front ? 0.0 : factors.z, aa);
}

ToonSurface azureToonSurface(PackedMaterialSurfaceProfile p, uint flags, uint lighting,
                             vec3 albedo, vec3 geom, vec3 n) {
    vec2 capUv = 0.5 + vec2(dot(n, azureView.cameraRight.xyz), -dot(n, azureView.cameraUp.xyz)) * 0.5;
    vec4 cap = p.rows[16];
    if ((flags & 32u) != 0u) cap *= texture(AZ_TEX_MATCAP, capUv);
    vec4 reflection = p.rows[17];
    if ((flags & 256u) != 0u) reflection *= azureSamplePrimaryUv(AZ_TEX_SHADOW_COLOR_LUT, textureCoordinate);
    vec3 border = (flags & 4u) != 0u
        ? azureSamplePrimaryUv(AZ_TEX_METALLIC_ROUGHNESS, textureCoordinate).rgb : vec3(1);
    float shade = (flags & 16u) != 0u ? azureSamplePrimaryUv(AZ_TEX_STYLE_MASK, textureCoordinate).r : 1.0;
    return ToonSurface(albedo, n, geom, toonUnit(azureView.cameraPosition.xyz - worldPosition),
        border, shade, cap, reflection, azureToonResponse(uint(p.rows[4].w), flags, gl_FrontFacing, lighting),
        (flags & 1u) != 0u,
        p.rows[18].z, p.rows[18].x, p.rows[18].y);
}

void azureToonApplyAxis(inout ToonLight l, vec3 moment, vec3 gradient, vec3 lamps) {
    vec3 dominant = toonBandAxis(moment, gradient, lamps, l.direction);
    l.directionDelta = distance(dominant, l.direction);
    l.direction = dominant;
}

void azureToonAmbient(inout ToonLight l, ToonSurface s, bool surface, bool anchored,
                      float lastMip, vec3 lamps) {
    vec3 position = anchored ? instanceFaceFrame[3].xyz : worldPosition;
    IrradianceTerms sh = sampleSceneIrradiance(position, s.geometricNormal, surface && !anchored);
    float scale = azureLighting.irradianceParameters.x;
    vec3 gradient = (sh.linear[0].xyz + sh.linear[1].xyz + sh.linear[2].xyz) * (scale / 3.0);
    vec3 moment = toonMainMoment(l.direction, l.direct);
    vec3 axis = toonProbeAxis(moment, gradient);
    vec3 environmentAxis = dot(axis, axis) > 0.0 ? axis : l.direction;
    azureToonApplyAxis(l, moment, gradient, lamps);
    vec3 n = axis * (2.0 / 3.0);
    vec3 evenPart = vec3(sh.linear[0].w, sh.linear[1].w, sh.linear[2].w) + quadraticIrradiance(sh, n);
    vec3 oddPart = vec4(n, 0) * sh.linear;
    l.sky += (evenPart + oddPart) * scale;
    l.ground = (evenPart - oddPart) * scale;
    if (sh.weight < 1.0) {
        float residual = azureLighting.clusterLighting.y * (1.0 - sh.weight);
        l.sky += textureLod(AZ_TEX_ENVIRONMENT, directionToEquirectangular(environmentAxis), lastMip).rgb * residual;
        l.ground += textureLod(AZ_TEX_ENVIRONMENT, directionToEquirectangular(-environmentAxis), lastMip).rgb * residual;
    }
}

ToonLight azureToonLight(SceneLightReceiver lightReceiver, ToonSurface s, bool skipShadow, float sourceTag, bool anchored) {
    bool surface = AZURE_MATERIAL_CLASS == 0u;
    vec3 axis = azureLighting.mainLightDirection.w > 0.5
        ? azureLighting.mainLightDirection.xyz : normalize(vec3(0.48, 0.82, 0.32));
    ToonLight l = ToonLight(axis, vec3(0), vec3(0), vec3(0), vec3(0), 1.0, 0.0);
    vec3 lamps = vec3(0.0);
    bool shadowOwner = azureLighting.mainLightDirection.w > 0.5;
    if (AZURE_VIEW_SCENE_LIGHTING) {
        uint count = uint(max(azureLighting.clusterGrid.w, 0.0));
        uint receiver = surface ? 1u : 2u;
        uint rangeId = surface ? AZURE_CLUSTER_SURFACE_RANGE : AZURE_CLUSTER_CHARACTER_RANGE;
        uvec2 range = azureClusterLightRange(azureMaterialClusterIndex(), rangeId);
        float designated = surface ? -1.0 : azureLighting.nprLightingParameters.y;
        bool useDesignated = designated >= 0.0 && designated < float(count);
        for (uint i = 0u; i < range.y; ++i) {
            uint id = clusterIndexData.indices[range.x + i];
            if (id >= count) continue;
            ClusterLight source = sceneLightData.lights[id];
            if ((uint(source.boxParameters.w) & receiver) == 0u || source.characterResponse.x >= 2.0) continue;
            SceneLightSample incident = sampleSceneLight(source, lightReceiver, false);
            vec3 flux = source.colorIntensity.rgb * source.colorIntensity.w * incident.attenuation;
            bool cascade = source.coneType.y > 1.5 && source.directionOuter.w > 0.5;
            if (useDesignated ? float(id) == designated : cascade) {
                l.direction = incident.direction;
                l.direct += flux;
                shadowOwner = cascade;
            } else {
                // Shape, distance and shadow attenuation are already in flux.
                // Apply the normal once, to the combined direction in the bands.
                l.sky += flux;
                lamps += incident.direction * dot(flux, vec3(1.0 / 3.0));
            }
        }
    } else {
        l.direct = vec3(1.0);
    }
    if (!skipShadow && shadowOwner) {
        float cosine = max(dot(s.geometricNormal, axis), 0.0);
#if defined(AZURE_SHADOW_HISTORY)
        l.visibility = azureSampleShadowHistory(cosine);
#else
        l.visibility = sampleShadowMap(cosine);
#endif
    }
    float lastMip = float(textureQueryLevels(AZ_TEX_ENVIRONMENT) - 1);
    if (AZURE_VIEW_SCENE_LIGHTING && sourceTag >= 3.0) {
        // Static indirect light is already integrated over the surface hemisphere.
        // Keep dynamic lamps, shadow visibility and direct toon bands independent.
        vec3 irradiance = texture(AZ_TEX_STYLE_MASK, lightmapCoordinate).rgb * (sourceTag - 3.0);
        l.sky += irradiance;
        l.ground = irradiance;
        azureToonApplyAxis(l, toonMainMoment(l.direction, l.direct), vec3(0), lamps);
    } else if (AZURE_VIEW_SCENE_LIGHTING) {
        azureToonAmbient(l, s, surface, anchored, lastMip, lamps);
    }
    if (s.response.applyReflection && s.reflection.a > 0.0) {
        vec2 uv = directionToEquirectangular(reflect(-s.view, s.normal));
        l.reflection = textureLod(AZ_TEX_ENVIRONMENT, uv, (1.0 - s.smoothness) * lastMip).rgb
            * azureLighting.clusterLighting.y;
    }
    return l;
}

void azureWriteStylizedToon(SceneLightReceiver lightReceiver, vec3 albedo, vec3 geom, vec3 n) {
    PackedMaterialSurfaceProfile p = materialSurfaceProfiles.profiles[material.materialPadding >> 1u];
    uint flags = uint(p.rows[18].w);
    uint receiver = uint(material.styleParameters.w);
    ToonSurface s = azureToonSurface(p, flags, receiver, albedo, geom, n);
    int isolation = int(floor(AZURE_QA_ISOLATION + 0.5));
    bool skipShadow = int(floor(azureSurfaceView.qaParameters.y + 0.5)) == 2 && azureSurfaceView.qaParameters.z < 0.5;
#if defined(AZURE_OPAQUE_SNAPSHOT)
    if (azureReflection.screenReflectionTrace.x > 0.5) { isolation = 0; skipShadow = false; }
#endif
    lightReceiver.receiveLocalShadows = (receiver & 1u) != 0u;
    ToonEdge edge = azureToonEdge(p, flags, gl_FrontFacing ? 0u : receiver);
    ToonLight l = azureToonLight(lightReceiver, s, skipShadow, p.rows[22].y, (flags & 512u) != 0u);
    ToonResult r = evaluateStylizedToon(azureToonBands(p), edge, s, l);
    vec3 color = r.color * p.rows[19].w;
    vec3 emission = vec3(0.0);
    if (material.emissiveStrength > 0.0)
        emission = azureSamplePrimaryUv(AZ_TEX_SPECULAR_EMISSIVE, textureCoordinate).rgb
            * material.emissiveStrength * material.styleParameters.rgb;
    color += emission;
    if (isolation == 1) color = albedo;
    if (isolation == 2) color = r.bands;
    if (isolation == 3) color = vec3(l.visibility);
    if (isolation == 4 || isolation == 6) color = r.specular * 3.0;
    if (isolation == 5) color = (r.rim + r.backlight) * 3.0;
    if (isolation == 7) color = emission;
    if (isolation == 8) color = materialClassColor(AZURE_MATERIAL_CLASS);
    if (isolation == 9) color = s.borderMask;
    if (isolation == 10) color = l.sky;
    if (isolation == 11) color = r.diffuse;
    if (isolation == 17) color = vec3(1.0 - s.smoothness);
    if (isolation == 19) color = r.directSpecular;
    if (isolation == 20) color = r.environment;
    if (isolation == 21) color = n * .5 + .5;
    if (isolation == 25) color = l.ground;
    if ((material.materialPadding & AZURE_SELECTED_PADDING) != 0u)
        color = mix(color, vec3(0.96, 0.62, 0.10), 0.42);
    outputColor = vec4(color, 1);
    vec4 normals = vec4(n * 0.5 + 0.5, 0.0);
#if defined(AZURE_OPAQUE_SNAPSHOT)
    if (AZURE_MATERIAL_CLASS == 2u) outputColor.a = 2.0;
    float depth = dot(worldPosition - azureView.cameraPosition.xyz, azureView.cameraForward.xyz);
    outputNormal = encodeReflectionSurface(depth, n, 1.0);
#if !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
    outputSinglePassNormal = normals;
    outputSinglePassSsrResponse = vec4(0, 0, 0, azureSnapshotResponseAlpha(false));
    outputSinglePassSsrAmbient = vec4(0);
#endif
#else
    outputNormal = normals;
    azureWriteDisplayMask(1.0);
#endif
}

struct ProjectedHairProfile {
    vec4 shiftsIntensityRange;
    vec4 edgeNormalDirection;
    vec4 secondaryColor;
    vec4 objectX, objectY, objectZ;
};
struct PackedMaterialSurfaceProfile {
    vec4 rows[23];
};
#include "unlit_texture_layers.glsl"
layout(set=1, std430, binding = 27) readonly buffer MaterialSurfaceProfiles {
    PackedMaterialSurfaceProfile profiles[];
} materialSurfaceProfiles;
#if defined(AZURE_HAIR_PRIMARY_MIP)
vec4 selectProjectedHairPrimaryMip(sampler2D image, vec2 uv, vec4 implicitSample, int biasLane) {
    if (AZURE_MATERIAL_CLASS != 3U) return implicitSample;
    uint profile = material.materialPadding >> 1U;
    uint flags = uint(materialSurfaceProfiles.profiles[profile].rows[6].w + .5);
    if ((flags & 16U) == 0u) return implicitSample;
    vec2 size = vec2(textureSize(image, 0));
    float lod = azureAxisDiagonalMipLod(azurePrimaryUvDx * size, azurePrimaryUvDy * size);
    float bias = materialSurfaceProfiles.profiles[profile].rows[12][biasLane];
    bool atBoundary = abs(fract(lod + bias) - .5) <= 1.0 / 256.0;
    vec4 explicitSample = textureLod(image, uv, lod);
    return mix(explicitSample, implicitSample, bvec4(atBoundary));
}
vec4 sampleProjectedHairPrimaryMip(sampler2D image, vec2 uv, int biasLane) {
    return selectProjectedHairPrimaryMip(image, uv, azureSamplePrimaryUv(image, uv), biasLane);
}
#else
#define sampleProjectedHairPrimaryMip(image, uv, biasLane) azureSamplePrimaryUv(image, uv)
#endif
float azureMaterialRadianceScale() {
    return materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[19].w;
}
#if defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
// FP16 response flags: SSR in bit 0, linear display in bit 1, deferred screen rim in bit 2.
float azureSnapshotResponseAlpha(bool receivesSsr) {
    float linearDisplay = materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[21].x;
    return (receivesSsr ? 1.0 : 0.0) + 2.0 * linearDisplay;
}
#endif
#if !defined(AZURE_OPAQUE_SNAPSHOT)
void azureWriteDisplayMask(float coverage) {
    float sceneWeight = 1.0 - materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[21].x;
    outputDisplayMask = vec4(sceneWeight, 0, 0, coverage);
}
#endif
ProjectedHairProfile loadProjectedHairSurfaceProfile(uint index) {
    PackedMaterialSurfaceProfile p = materialSurfaceProfiles.profiles[index];
    return ProjectedHairProfile(p.rows[0], p.rows[1], p.rows[2], p.rows[3], p.rows[4], p.rows[5]);
}
// Reconstruct the perspective-correct quad before projecting the radial normal.
vec2 projectedMatcapUv(vec2 uv, vec3 normal, vec4 tangent, mat3 worldToView, float normalScale) {
    vec2 radial = fract(uv) * 2.0 - 1.0;
    vec3 local = vec3(-radial * normalScale, sqrt(max(1.0 - dot(radial, radial), 0.0)));
    vec3 bitangent = cross(normal, tangent.xyz) * tangent.w;
    vec3 viewNormal = characterEyeSafeNormalize(worldToView * mat3(tangent.xyz, bitangent, normal) * local);
    return viewNormal.xy * .5 + .5;
}

mat2 projectedMatcapGradients(vec2 uv, vec3 normal, vec4 tangent, mat3 transform, float normalScale,
                              vec2 centerUv) {
    vec2 lane = vec2(ivec2(gl_FragCoord.xy) & ivec2(1));
    vec2 offsets[3] = vec2[3](-lane, vec2(0, 1) - lane, vec2(1, 1) - lane);
    float reciprocalW = gl_FragCoord.w;
    vec2 uvOverW = uv * reciprocalW;
    vec3 normalOverW = normal * reciprocalW;
    vec4 tangentOverW = tangent * reciprocalW;
    vec2 stepW = vec2(dFdxFine(reciprocalW), dFdyFine(reciprocalW));
    mat2 uvStep = mat2(dFdxFine(uvOverW), dFdyFine(uvOverW));
    mat2x3 normalStep = mat2x3(dFdxFine(normalOverW), dFdyFine(normalOverW));
    mat2x4 tangentStep = mat2x4(dFdxFine(tangentOverW), dFdyFine(tangentOverW));
    mat2 fallback = mat2(dFdxCoarse(centerUv), dFdyCoarse(centerUv));
    vec2 coords[3];
    for (int sampleIndex = 0; sampleIndex < 3; ++sampleIndex) {
        vec2 offset = offsets[sampleIndex];
        float w = reciprocalW + dot(stepW, offset);
        if (w <= 0.0) return fallback;
        coords[sampleIndex] =
            projectedMatcapUv((uvOverW + uvStep * offset) / w, (normalOverW + normalStep * offset) / w,
                              (tangentOverW + tangentStep * offset) / w, transform, normalScale);
    }
    return mat2(coords[2] - coords[1], coords[1] - coords[0]);
}
struct EyeSurfaceProfile {
    vec4 shape, highlight, scattering, matcap, directWeights, uvScaleOffset;
};
EyeSurfaceProfile loadEyeSurfaceProfile(uint index) {
    PackedMaterialSurfaceProfile p = materialSurfaceProfiles.profiles[index];
    return EyeSurfaceProfile(p.rows[0], p.rows[1], p.rows[2], p.rows[3], p.rows[4], p.rows[5]);
}

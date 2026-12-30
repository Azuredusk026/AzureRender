#version 450
#extension GL_GOOGLE_include_directive : require

#if defined(AZURE_BINDLESS)
#extension GL_EXT_nonuniform_qualifier : require
layout(set=1, binding=1) uniform sampler2D textureArray[];
#define AZURE_ALBEDO textureArray[nonuniformEXT(drawData.indices.y)]
#define AZURE_EMISSION textureArray[nonuniformEXT(drawData.indices.y + 3u)]
#else
layout(set=1, binding=1) uniform sampler2D baseMap;
layout(set=1, binding=4) uniform sampler2D emissiveMap;
#define AZURE_ALBEDO baseMap
#define AZURE_EMISSION emissiveMap
#endif

#include "surface_camera_fields.glsl"
#include "material_cutout.glsl"
#include "environment_unlit.glsl"
layout(set=1, std430,binding=24) readonly buffer IrradianceCells { vec4 irradianceCells[]; };
#include "dynamic_irradiance.glsl"

layout(push_constant) uniform Draw {
    mat4 model;
    uvec4 indices;
    vec4 controls;
    vec4 coverage;
} drawData;
layout(location=0) in vec2 uv;
layout(location=1) in vec3 worldNormal;
layout(location=2) in float clipDistance;
layout(location=3) in vec3 worldPosition;
layout(location=4) in vec3 vertexTint;
layout(location=0) out vec4 radiance;

void main() {
    vec4 albedo = texture(AZURE_ALBEDO,uv);
    vec3 emission = texture(AZURE_EMISSION,uv).rgb * drawData.controls.w;
    uint flags = drawData.indices.z;
    int mode = (flags & 4u) != 0u ? AZURE_CUTOUT_BAYER4 : 1;
    if (clipDistance < 0.0 || !azureCutoutCovered(mode, drawData.controls.z, albedo.a)) discard;
    if (drawData.indices.w == 0u) {
        // A partially faded occluder writes depth only on covered samples.
        // Filtered mirror taps average a fixed 4x4 Bayer pattern.
        if (drawData.coverage.x < 1.0) {
            const int rank[16]=int[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
            ivec2 cell=ivec2(gl_FragCoord.xy)&ivec2(3);
            if (drawData.coverage.x*16.0 <= float(rank[cell.x+4*cell.y])+.5) discard;
        }
        // Keep depth, restore the premultiplied background and its probe/SSR.
        radiance=vec4(0);
        return;
    }
    vec3 eye=azureView.cameraPosition.xyz - 2.0*dot(azurePlanar.planarEquation,vec4(azureView.cameraPosition.xyz,1))*azurePlanar.planarEquation.xyz;
    float coverage=1.0-smoothstep(.8,1.0,length(worldPosition-eye)/azurePlanar.planarFilter.z);
    coverage *= drawData.coverage.x;
    if (coverage <= 0.0) discard;
    vec3 normal = normalize(worldNormal);
    // One non-recursive diffuse pass, with the same dynamic incident field.
    vec3 diffuse = azureLighting.nprAmbientColor.rgb;
    diffuse += max(0.0,dot(normal,azureLighting.mainLightDirection.xyz)) * azureLighting.nprMainRadiance.rgb * azureLighting.nprMainRadiance.w;
    if ((uint(azureLighting.irradianceDimensionsEnabled.w+.5)&16u)!=0u)
        diffuse += sampleDynamicIrradiance(worldPosition,normal);
    if ((flags & 1u) != 0u) diffuse = vec3(1);
    if ((flags & 2u) != 0u) {
        vec4 factor = vec4(drawData.coverage.yzw, float((flags & 8u) != 0u));
        albedo.rgb = azureEnvironmentBase(albedo.rgb, vertexTint, factor);
    } else {
        emission *= drawData.coverage.yzw;
    }
    radiance=vec4(albedo.rgb * diffuse + emission,1)*coverage;
}

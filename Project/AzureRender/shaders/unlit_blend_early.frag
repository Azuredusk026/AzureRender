#version 450
#extension GL_GOOGLE_include_directive : require
#if defined(AZURE_BINDLESS)
#extension GL_EXT_nonuniform_qualifier : require
#endif

layout(early_fragment_tests) in;

#include "light_attenuation.glsl"
#include "character_diffuse.glsl"
#include "character_surface.glsl"
#include "fragment_sampling.glsl"

layout(set=1, binding = 18) uniform sampler2D overlaySceneDepth;

#include "surface_camera_fields.glsl"

#if defined(AZURE_BINDLESS)
layout(set=1, binding = 1) uniform sampler2D textureArray[];
#define AZ_TEX_BASE_COLOR textureArray[nonuniformEXT(material.textureBase + 0u)]
#define AZ_TEX_SPECULAR_EMISSIVE textureArray[nonuniformEXT(material.textureBase + 3u)]
#define AZ_TEX_STYLE_MASK textureArray[nonuniformEXT(material.textureBase + 4u)]
#define AZ_TEX_SHADOW_COLOR_LUT textureArray[nonuniformEXT(material.textureBase + 8u)]
#else
layout(set=1, binding = 1) uniform sampler2D baseColorTexture;
layout(set=1, binding = 5) uniform sampler2D specularEmissiveTexture;
layout(set=1, binding = 6) uniform sampler2D styleMaskTexture;
layout(set=1, binding = 25) uniform sampler2D shadowColorLutTexture;
#define AZ_TEX_BASE_COLOR baseColorTexture
#define AZ_TEX_SPECULAR_EMISSIVE specularEmissiveTexture
#define AZ_TEX_STYLE_MASK styleMaskTexture
#define AZ_TEX_SHADOW_COLOR_LUT shadowColorLutTexture
#endif

#include "cluster_light_ranges.glsl"

#include "material_push.glsl"

#define AZURE_SELECTED_PADDING 1U

#include "mesh_fragment_inputs.glsl"

layout(location = 0) out vec4 outputColor;
layout(location = 1) out vec4 outputNormal;
layout(location = 2) out vec4 outputDisplayMask;

struct SceneLightSample { vec3 incoming; vec3 direction; float distanceSquared; float attenuation; };
SceneLightSample sampleSceneLight(ClusterLight light, vec3 position, bool projectedDistance) {
    vec3 toLight = light.positionRadius.xyz - position;
    if (projectedDistance) toLight = light.directionOuter.xyz * dot(toLight, light.directionOuter.xyz);
    float distanceSquared = dot(toLight, toLight);
    float distanceToLight = sqrt(distanceSquared);
    float lightRadius = max(light.positionRadius.w, 0.001);
    float attenuation = localLightDistanceWeight(distanceSquared, lightRadius, light.coneType.z, light.coneType.w);
    vec3 pointDirection = toLight / max(distanceToLight, 0.001);
    if (light.coneType.y > 1.5) { pointDirection = -light.directionOuter.xyz; attenuation = 1.0; }
    else if (light.coneType.y > 0.5) {
        float cone = clamp((dot(-pointDirection, light.directionOuter.xyz) - light.directionOuter.w)
            / max(light.coneType.x - light.directionOuter.w, 0.000001), 0.0, 1.0);
        if (light.coneType.x == light.directionOuter.w) cone = step(light.directionOuter.w, dot(-pointDirection, light.directionOuter.xyz));
        attenuation *= cone * cone;
    }
    attenuation *= lightInfluenceBoxWeight(position, light.boxRows[0], light.boxRows[1], light.boxRows[2], light.boxParameters);
    return SceneLightSample(toLight, pointDirection, distanceSquared, attenuation);
}

struct PackedMaterialSurfaceProfile { vec4 rows[23]; };
#include "unlit_texture_layers.glsl"
layout(set=1, std430, binding = 27) readonly buffer MaterialSurfaceProfiles {
    PackedMaterialSurfaceProfile profiles[];
} materialSurfaceProfiles;

#include "unlit_surface_sample.glsl"

void main() {
    vec3 geometricNormal = normalize(worldNormal);
    if (!gl_FrontFacing) {
        geometricNormal = -geometricNormal;
    }
    PackedMaterialSurfaceProfile p = materialSurfaceProfiles.profiles[material.materialPadding >> 1U];
    vec4 baseColor = vec4(0.0);
    vec4 layered = azureSampleUnlitSurface(p, baseColor);
    vec3 color = layered.rgb;
    float alpha = layered.a;
    if (azureLighting.nprLightingParameters.x > 0.5 && p.rows[15].w > 1.5) {
        uint gridX = max(uint(azureLighting.clusterGrid.x), 1U);
        uint gridY = max(uint(azureLighting.clusterGrid.y), 1U);
        uint gridZ = max(uint(azureLighting.clusterGrid.z), 1U);
        vec2 screenUv = AZURE_FRAGMENT_COORD.xy / max(azureView.clipViewport.zw, vec2(1.0));
        uint clusterX = min(uint(clamp(screenUv.x, 0.0, 0.999999) * float(gridX)), gridX - 1U);
        uint clusterY = min(uint(clamp(screenUv.y, 0.0, 0.999999) * float(gridY)), gridY - 1U);
        float nearDepth = max(azureView.clipViewport.x, 0.001);
        float farDepth = max(azureView.clipViewport.y, nearDepth + 0.001);
        float viewDepth = max(dot(worldPosition - azureView.cameraPosition.xyz, azureView.cameraForward.xyz), nearDepth);
        float logarithmicDepth = log(viewDepth / nearDepth) / log(farDepth / nearDepth);
        uint clusterZ = min(uint(clamp(logarithmicDepth, 0.0, 0.999999) * float(gridZ)), gridZ - 1U);
        uvec2 range = azureClusterLightRange((clusterZ * gridY + clusterY) * gridX + clusterX, AZURE_CLUSTER_CHARACTER_BLEND_RANGE);
        uint count = uint(max(azureLighting.clusterGrid.w, 0.0));
        float attenuation = 1.0;
        for (uint offset = 0U; offset < range.y; ++offset) {
            uint index = clusterIndexData.indices[range.x + offset];
            if (index >= count) continue;
            ClusterLight light = sceneLightData.lights[index];
            bool blend = light.characterResponse.x == 2.0 || light.characterResponse.x == 3.0;
            if (!blend || (uint(light.boxParameters.w) & 2U) == 0U) continue;
            SceneLightSample lightSample = sampleSceneLight(light, worldPosition, light.characterResponse.x == 3.0);
            if (lightSample.attenuation > 0.0001) {
                float weight = characterColorBlendWeight(lightSample.attenuation, dot(geometricNormal, lightSample.direction), light.characterResponse.yz);
                attenuation *= 1.0 - weight;
            }
        }
        if (attenuation < 1.0) color *= attenuation;
    }
    float radianceScale = p.rows[19].w;
    if (radianceScale != 1.0) color *= radianceScale;
    outputColor = vec4(color, alpha);
    if ((material.materialPadding & AZURE_SELECTED_PADDING) != 0U) {
        outputColor.rgb = mix(outputColor.rgb, vec3(0.96, 0.62, 0.10), 0.42);
        outputColor.a = 1.0;
    }
    outputColor.a *= material.nodeOpacity;
    float sceneWeight = 1.0 - p.rows[21].x;
    outputDisplayMask = vec4(sceneWeight, 0.0, 0.0, outputColor.a);
    float platformMask = step(0.5, material.showcasePlatform);
    float participation = (1.0 - platformMask) * material.featureParameters.x
        * mix(1.0, 0.68, clamp(material.matcapColor.a, 0.0, 1.0));
    if (azureLighting.clusterLighting.x > 0.5) participation = 0.0;
    outputNormal = vec4(geometricNormal * 0.5 + 0.5, participation);
}

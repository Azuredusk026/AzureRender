#version 450
#extension GL_GOOGLE_include_directive : require
#include "node_opacity.glsl"
#include "fragment_sampling.glsl"
#include "material_cutout.glsl"
#include "material_primary_uv.glsl"
#if defined(AZURE_SNAPSHOT_DEPTH)
#include "material_sampling.glsl"
#endif
#if defined(AZURE_SNAPSHOT_DEPTH) || (defined(AZURE_REFERENCE_MATERIAL_UV) && defined(AZURE_INDEPENDENT_COVERAGE) && !defined(AZURE_GEOMETRY_SAMPLES))
#define DEPTH_FEATURES layout(offset=116) uint features;
#else
#define DEPTH_FEATURES
#endif
#if defined(AZURE_BINDLESS)
#extension GL_EXT_nonuniform_qualifier : require
layout(set=1, binding=1) uniform sampler2D textures[];
layout(push_constant) uniform Material { float alphaCutoff; int alphaMode; DEPTH_FEATURES layout(offset=136) uint textureBase; layout(offset=140) float nodeOpacity; } material;
#define BASE textures[nonuniformEXT(material.textureBase)]
#else
layout(set=1, binding=1) uniform sampler2D baseColor;
layout(push_constant) uniform Material { float alphaCutoff; int alphaMode; DEPTH_FEATURES layout(offset=140) float nodeOpacity; } material;
#define BASE baseColor
#endif
#if defined(AZURE_INDEPENDENT_COVERAGE)
#undef BASE
#if defined(AZURE_BINDLESS)
#define BASE textures[nonuniformEXT(material.textureBase+2u)]
#else
layout(set=1, binding=3) uniform sampler2D independentCoverage;
#define BASE independentCoverage
#endif
#endif
#include "scene_camera_fields.glsl"
layout(location=2) AZURE_SAMPLE in vec2 textureCoordinate;
layout(location=3) AZURE_SAMPLE in vec3 worldPosition;
layout(location=14) AZURE_SAMPLE in vec3 opacityCoordinate;
#if defined(AZURE_SNAPSHOT_DEPTH)
layout(location=1) out float linearDepth;
#else
layout(location=0) out float linearDepth;
#endif
void main() {
    azurePreparePrimaryUv(textureCoordinate);
    if(!azureNodeOpacityCovered(opacityCoordinate,material.nodeOpacity)) discard;
#if defined(AZURE_SNAPSHOT_DEPTH)
    if(azureCutoutMode(material.alphaMode)){
        #if defined(AZURE_GEOMETRY_SAMPLES)
        float alpha=azureTemporalMaskAlpha(BASE,textureCoordinate,azurePrimaryDx(textureCoordinate),azurePrimaryDy(textureCoordinate));
#else
        float alpha=(material.features&0x40000000u)!=0u
            ?azureTemporalMaskAlpha(BASE,textureCoordinate,azurePrimaryDx(textureCoordinate),azurePrimaryDy(textureCoordinate))
            :azureSampleCoverageAlpha(BASE,textureCoordinate,material.features);
#endif
        if(!azureCutoutCovered(material.alphaMode, material.alphaCutoff, alpha)) discard;
    }
#else
    if(azureCutoutMode(material.alphaMode) && !azureCutoutCovered(material.alphaMode, material.alphaCutoff,
        azureSampleCoverageAlpha(BASE,textureCoordinate,material.features))) discard;
#endif
    linearDepth=dot(worldPosition-azureView.cameraPosition.xyz,azureView.cameraForward.xyz);
}

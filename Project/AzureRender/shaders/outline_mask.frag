#version 450
#extension GL_GOOGLE_include_directive : require
#if defined(AZURE_BINDLESS)
#extension GL_EXT_nonuniform_qualifier : require
layout(set=1, binding=1) uniform sampler2D textures[];
layout(push_constant) uniform Material { float cutoff; int alphaMode; layout(offset=116) uint features; layout(offset=136) uint textureBase; } material;
#define BASE textures[nonuniformEXT(material.textureBase)]
#else
layout(set=1, binding=1) uniform sampler2D baseColor;
layout(push_constant) uniform Material { float cutoff; int alphaMode; layout(offset=116) uint features; } material;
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
#include "material_sampling.glsl"
#include "fragment_sampling.glsl"
#include "material_cutout.glsl"
#include "material_primary_uv.glsl"
layout(location=2) AZURE_SAMPLE in vec2 textureCoordinate;
layout(location=0) out float coverage;
void main() {
    azurePreparePrimaryUv(textureCoordinate);
    if(azureCutoutMode(material.alphaMode)){
        float alpha=(material.features&0x40000000u)!=0u
            ?azureTemporalMaskAlpha(BASE,textureCoordinate,azurePrimaryDx(textureCoordinate),azurePrimaryDy(textureCoordinate))
            :azureSampleCoverageAlpha(BASE,textureCoordinate,material.features);
        if(!azureCutoutCovered(material.alphaMode, material.cutoff, alpha))discard;
    }
    coverage=1.0;
}

#include "material_cutout.glsl"
#include "environment_unlit.glsl"

// Unlit surfaces can emit beauty before lighting evaluation.
// Other diagnostics and feature combinations retain their complete entry path.
bool azureWritePlainUnlitBeauty(vec4 baseColor,vec3 geometricNormal,float platformMask){
    uint features=AZURE_MATERIAL_FEATURES;
    bool environment = AZURE_MATERIAL_CLASS == 10U;
    if (environment) {
        if (AZURE_ALPHA_MODE == AZURE_CUTOUT_BAYER4) {
            float alpha = baseColor.a;
            if ((features & 0x40000000U) != 0U)
                alpha = azureTemporalMaskAlpha(AZ_TEX_BASE_COLOR, textureCoordinate,
                                               azurePrimaryDx(textureCoordinate), azurePrimaryDy(textureCoordinate));
            if (!azureCutoutCovered(AZURE_ALPHA_MODE, material.alphaCutoff, alpha)) discard;
        }
        baseColor.rgb = azureEnvironmentBase(baseColor.rgb, vertexColorRgb, material.styleParameters);
    } else if (AZURE_ALPHA_MODE != 0 || (AZURE_MATERIAL_CLASS != 0U && AZURE_MATERIAL_CLASS != 8U)
               || (features & 262144U) == 0U || (features & ~0xc0040028U) != 0U) return false;
    int isolation=int(floor(AZURE_QA_ISOLATION+.5));
    int effect=int(floor(azureSurfaceView.qaParameters.y+.5));
    bool disabled=azureSurfaceView.qaParameters.z<.5;
#if defined(AZURE_OPAQUE_SNAPSHOT)
    if(azureReflection.screenReflectionTrace.x>.5){isolation=0;effect=0;disabled=false;}
#endif
    if(isolation!=0)return false;
    vec3 emission=texture(AZ_TEX_SPECULAR_EMISSIVE,textureCoordinate).rgb
        *material.emissiveStrength*float((features&8U)!=0U);
    if(effect==6&&disabled)emission=vec3(0);
    outputColor=vec4(baseColor.rgb+emission,1);
    float radianceScale=azureMaterialRadianceScale();
    if(radianceScale!=1.0)outputColor.rgb*=radianceScale;
    if((material.materialPadding&AZURE_SELECTED_PADDING)!=0U)
        outputColor.rgb=mix(outputColor.rgb,vec3(.96,.62,.10),.42);
#if defined(AZURE_OPAQUE_SNAPSHOT)
    outputNormal=vec4(dot(worldPosition-azureView.cameraPosition.xyz,azureView.cameraForward.xyz),0,0,1);
#if !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
    float participation=(1-platformMask)*material.featureParameters.x
        *mix(1.0,.68,clamp(material.matcapColor.a,0.0,1.0));
    if(azureLighting.clusterLighting.x>.5)participation=0;
    outputSinglePassNormal=vec4(geometricNormal*.5+.5,participation);
    outputSinglePassSsrResponse=vec4(0.0, 0.0, 0.0, azureSnapshotResponseAlpha(false));
    outputSinglePassSsrAmbient=vec4(0.0);
#endif
#else
    float participation=(1-platformMask)*material.featureParameters.x
        *mix(1.0,.68,clamp(material.matcapColor.a,0.0,1.0));
    if(azureLighting.clusterLighting.x>.5)participation=0;
    outputNormal=vec4(geometricNormal*.5+.5,participation);
    azureWriteDisplayMask(1.0);
#endif
    return true;
}

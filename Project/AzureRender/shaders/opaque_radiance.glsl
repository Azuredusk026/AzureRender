#include "surface_radiance_identity.glsl"
#define AZURE_RADIANCE_BINDING 38
#include "opaque_radiance_record.glsl"

layout(location=15,component=1) flat in uvec2 surfaceRadianceSource;
layout(location=15,component=3) flat in uint surfaceRadianceDrawSlot;

bool opaqueSurfaceAddress(out uint pixel, out uvec4 key) {
    uvec2 xy = uvec2(gl_FragCoord.xy);
    uint width = material.opaqueRowWidth;
    if (width == 0u || xy.x >= width || xy.y >= opaquePixelCount() / width) return false;
    pixel = xy.y * width + xy.x;
    key = azureSurfaceRadianceIdentity(gl_FragCoord.z, surfaceRadianceSource,
                                       uint(gl_PrimitiveID), material.materialPadding);
    return true;
}

bool opaqueSurfaceEnabled() {
    return (azureOrdinaryOpaque
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        || (azureLitSurface && azureFixedMaterialClass == 4U)
#endif
        ) && material.nodeOpacity == 1.0 && surfaceRadianceDrawSlot == material.textureBase
        && azureLighting.clusterLighting.x > .5 && azureReflection.screenReflectionTrace.x > 1.5
        && int(floor(azureSurfaceView.qaParameters.x + .5)) == 0 && int(floor(azureSurfaceView.qaParameters.y + .5)) == 0
        && (material.materialPadding & AZURE_SELECTED_PADDING) == 0u;
}

#if defined(AZURE_OPAQUE_SNAPSHOT)
void storeOpaqueSurface(vec3 beauty, vec3 response, vec3 specular, bool eligible) {
    uint pixel;
    uvec4 key;
    if (gl_HelperInvocation || !opaqueSurfaceAddress(pixel, key)) return;
    float scale = azureMaterialRadianceScale();
    storeOpaqueRecord(pixel, key, beauty * scale, response * scale, specular * scale,
                      eligible && opaqueSurfaceEnabled());
}
#else
bool writeOpaqueSurface() {
    uint pixel;
    uvec4 key;
    bool match = opaqueSurfaceEnabled() && opaqueSurfaceAddress(pixel, key) && matchesOpaqueRecord(pixel, key);
    if (match) {
        float z = dot(worldPosition - azureView.cameraPosition.xyz, azureView.cameraForward.xyz);
        float snapshot = texelFetch(overlaySceneDepth, ivec2(gl_FragCoord.xy), 0).r;
        match = floatBitsToUint(z) == floatBitsToUint(snapshot);
    }
    // Keep the full material path and its implicit UV derivatives together.
    if (!subgroupAll(match || gl_HelperInvocation)) return false;
    if (gl_HelperInvocation) return true;
    vec4 reflection = sampleComputedScreenReflection(AZURE_FRAGMENT_COORD.xy / vec2(textureSize(opaqueSceneColor,0)));
    outputColor = vec4(resolveOpaqueRecord(pixel, reflection), 1.0);
    vec3 normal = normalize(worldNormal);
    if (!gl_FrontFacing) normal = -normal;
    float outline = 0.0;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    outline = (1.0 - clamp(material.showcasePlatform, 0.0, 1.0)) * material.featureParameters.x
        * mix(1.0, 0.68, clamp(material.matcapColor.a, 0.0, 1.0));
#endif
    outputNormal = vec4(normal * .5 + .5, outline);
    azureWriteDisplayMask(1.0);
    return true;
}
#endif

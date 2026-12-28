#version 450
#if defined(AZURE_OPAQUE_RADIANCE) && !defined(AZURE_OPAQUE_SNAPSHOT)
#extension GL_KHR_shader_subgroup_vote : require
#endif
#if defined(AZURE_OBJECT_SHADOW)
#extension GL_EXT_samplerless_texture_functions : require
#endif
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
#extension GL_KHR_shader_subgroup_quad : require
#extension GL_EXT_shader_quad_control : require
#extension GL_EXT_maximal_reconvergence : require
layout(quad_derivatives) in;
layout(full_quads) in;
#endif
#extension GL_GOOGLE_include_directive : require
#if defined(AZURE_SURFACE_RADIANCE_REUSE) && !defined(AZURE_OPAQUE_SNAPSHOT)
#extension GL_KHR_shader_subgroup_vote : require
#extension GL_EXT_shader_quad_control : require
#extension GL_EXT_maximal_reconvergence : require
layout(quad_derivatives) in;
layout(full_quads) in;
#endif
#if defined(AZURE_ORDINARY_EARLY_DEPTH) && !defined(AZURE_SURFACE_RADIANCE_FAST)
layout(early_fragment_tests) in;
#endif
#if !defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_GEOMETRY_SAMPLES) && \
    !defined(AZURE_ORDINARY_EARLY_DEPTH) && !defined(AZURE_SURFACE_RADIANCE_REUSE) && \
    !defined(AZURE_HAIR_PIXEL_INTEGRAL) && !defined(AZURE_PROJECTED_HISTORY_LAYER) && !defined(AZURE_VIEW_FOG)
// Independent coverage requires MASK. Only BLEND composites can bias a
// receiver. Keep implicit depth testing so discarded samples never write Z.
#if !defined(AZURE_INDEPENDENT_COVERAGE) || defined(AZURE_REFERENCE_MATERIAL_UV) || defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
#define AZURE_FACE_RECEIVER_DEPTH 1
layout(depth_less) out float gl_FragDepth;
#endif
#endif
#include "node_opacity.glsl"
#if defined(AZURE_VIEW_FOG)
#include "view_fog.glsl"
#endif

#if defined(AZURE_BINDLESS)
#extension GL_EXT_nonuniform_qualifier : require
#endif
#define AZURE_SEPARATE_SHADOW_SAMPLER 1
#include "shadow_compare.glsl"
#include "surface_response.glsl"
#include "material_roughness.glsl"
#include "normal_xy.glsl"
vec2 refractionHeightSlope(sampler2D heightMap,vec2 uv) {
    vec2 texel=1.0/vec2(textureSize(heightMap,0));
    float h=texture(heightMap,uv).r;
    return vec2(texture(heightMap,uv+vec2(texel.x,0)).r-h,
                texture(heightMap,uv+vec2(0,texel.y)).r-h);
}
#include "character_diffuse.glsl"
#include "specular_ramp.glsl"
#include "environment_specular.glsl"
#include "reflection_lod.glsl"
#include "reflection_surface.glsl"
#include "light_attenuation.glsl"
#include "character_surface.glsl"
#include "material_sampling.glsl"
#include "material_primary_uv.glsl"
#if defined(AZURE_REFERENCE_MATERIAL_UV) && !defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_GEOMETRY_SAMPLES)
#define AZURE_HAIR_PRIMARY_MIP 1
#endif
#include "texture_footprint.glsl"
#include "material_output_precision.glsl"
#include "material_specialization.glsl"
#include "fragment_sampling.glsl"
#include "irradiance_query.glsl"
#if defined(AZURE_HAIR_PIXEL_INTEGRAL) || defined(AZURE_GEOMETRY_SAMPLES)
const bool azureHairPixelIntegral=true;
#else
const bool azureHairPixelIntegral=false;
#endif

#if !defined(AZURE_OPAQUE_SNAPSHOT)
layout(binding = 18) uniform sampler2D overlaySceneDepth;
layout(binding = 19) uniform sampler2D opaqueSceneColor;
#include "screen_space_reflection.glsl"
layout(rgba32f,binding=37) uniform readonly image2D computedScreenReflection;
#include "reflection_bilinear.glsl"
#endif

layout(binding = 0) uniform CameraData {
#include "surface_camera_fields.glsl"
#if defined(AZURE_OBJECT_SHADOW)
    layout(offset=768) uvec4 referenceControl;
#endif
    layout(offset=800) vec4 planarEquation;
    vec4 planarX,planarY,planarSurface,planarFilter;
} camera;
#if defined(AZURE_PROBE_FIELD)
layout(binding=23) uniform sampler2DArray reflectionProbeTexture;
layout(std430,binding=33) readonly buffer ReflectionField {vec4 probeFieldRows[];};
#include "reflection_probe_field.glsl"
#else
layout(binding=23) uniform samplerCube reflectionProbeTexture;
#endif
layout(std430,binding=24) readonly buffer IrradianceCells { vec4 irradianceCells[]; };
#include "irradiance_grid.glsl"
#include "dynamic_irradiance.glsl"
#include "planar_reflection.glsl"
#if defined(AZURE_IRRADIANCE_CLIPMAP)
#include "irradiance_clipmap.glsl"
layout(binding=32) uniform sampler3D irradianceClipmapTextures[6];
#endif

#if defined(AZURE_BINDLESS)
// Indexed slots 0..1 are environment and toon ramp; material blocks follow.
layout(binding = 1) uniform sampler2D textureArray[];
#else
layout(binding = 1) uniform sampler2D baseColorTexture;
layout(binding = 2) uniform sampler2D normalTexture;
layout(binding = 3) uniform sampler2D metallicRoughnessTexture;
layout(binding = 4) uniform sampler2D environmentTexture;
layout(binding = 5) uniform sampler2D specularEmissiveTexture;
layout(binding = 6) uniform sampler2D styleMaskTexture;
layout(binding = 7) uniform sampler2D matcapTexture;
layout(binding = 8) uniform sampler2D hairDataTexture;
layout(binding = 11) uniform sampler2D toonRampTexture;
layout(binding = 12) uniform sampler2D faceSdfTexture;
layout(binding = 25) uniform sampler2D shadowColorLutTexture;
#endif

layout(binding=9) uniform texture2D mainShadowDepth;
layout(binding=28) uniform sampler sharedDepthSampler;
#define AZ_TEX_SHADOW sampler2D(mainShadowDepth,sharedDepthSampler)

#include "cluster_light_ranges.glsl"
layout(binding=20,std430) readonly buffer ShadowBounds { vec2 values[]; } shadowBounds;

#include "material_push.glsl"

layout(constant_id=0) const bool azureOrdinaryOpaque=false;
layout(constant_id=1) const uint azureFixedMaterialClass=0xffffffffU;
layout(constant_id=2) const uint azureFixedMaterialFeatureMask=0U;
layout(constant_id=3) const uint azureFixedMaterialFeatureValue=0U;
#define AZURE_SCENE_LIGHTING (azureLitSurface?1.0:camera.clusterLighting.x)
#define AZURE_NPR_LIGHTING (azureLitSurface?1.0:camera.nprLightingParameters.x)
// The renderer selects this variant only for a lit version-two character material
// with matching environment and shadow ownership, outside diagnostic modes.
#if (defined(AZURE_ORDINARY_EARLY_DEPTH) && defined(AZURE_EXTENDED_MATERIAL_LIGHTING) && !defined(AZURE_INDEPENDENT_COVERAGE)) || (!defined(AZURE_ORDINARY_EARLY_DEPTH) && !defined(AZURE_EXTENDED_MATERIAL_LIGHTING) && defined(AZURE_INDEPENDENT_COVERAGE))
layout(constant_id=5) const bool azureLitSurface=false;
layout(constant_id=6) const uint azureEnvironmentSources=0U;
layout(constant_id=7) const uint azureObjectShadow=0U;
#else
const bool azureLitSurface=false;
const uint azureEnvironmentSources=0U;
const uint azureObjectShadow=0U;
#endif
#if defined(AZURE_STATIC_ISOLATION)
layout(constant_id=4) const float azureStaticIsolation=0.0;
#define AZURE_QA_ISOLATION azureStaticIsolation
#else
#define AZURE_QA_ISOLATION (azureLitSurface?0.0:camera.qaParameters.x)
#endif
#define AZURE_MATERIAL_CLASS (azureOrdinaryOpaque?0U:(azureFixedMaterialClass!=0xffffffffU?azureFixedMaterialClass:material.materialClass))
#define AZURE_ALPHA_MODE (azureLitSurface?(azureFixedMaterialClass==3U?1:0):(azureOrdinaryOpaque?0:material.alphaMode))
// View-owned temporal sampling and coverage remain dynamic.
#define AZURE_MATERIAL_FEATURES azureSpecializedMaterialFeatures(azureOrdinaryOpaque,(material.materialFeatures&~azureFixedMaterialFeatureMask)|azureFixedMaterialFeatureValue)
#include "material_view_lighting.glsl"

#if defined(AZURE_BINDLESS)
#define AZ_TEX_BASE_COLOR textureArray[nonuniformEXT(material.textureBase + 0u)]
#define AZ_TEX_NORMAL textureArray[nonuniformEXT(material.textureBase + 1u)]
#define AZ_TEX_METALLIC_ROUGHNESS textureArray[nonuniformEXT(material.textureBase + 2u)]
#define AZ_TEX_SPECULAR_EMISSIVE textureArray[nonuniformEXT(material.textureBase + 3u)]
#define AZ_TEX_STYLE_MASK textureArray[nonuniformEXT(material.textureBase + 4u)]
#define AZ_TEX_MATCAP textureArray[nonuniformEXT(material.textureBase + 5u)]
#define AZ_TEX_HAIR_DATA textureArray[nonuniformEXT(material.textureBase + 6u)]
#define AZ_TEX_FACE_SDF textureArray[nonuniformEXT(material.textureBase + 7u)]
#define AZ_TEX_SHADOW_COLOR_LUT textureArray[nonuniformEXT(material.textureBase + 8u)]
#define AZ_TEX_ENVIRONMENT textureArray[0u]
#define AZ_TEX_TOON_RAMP textureArray[1u]
#else
#define AZ_TEX_BASE_COLOR baseColorTexture
#define AZ_TEX_NORMAL normalTexture
#define AZ_TEX_METALLIC_ROUGHNESS metallicRoughnessTexture
#define AZ_TEX_SPECULAR_EMISSIVE specularEmissiveTexture
#define AZ_TEX_STYLE_MASK styleMaskTexture
#define AZ_TEX_MATCAP matcapTexture
#define AZ_TEX_HAIR_DATA hairDataTexture
#define AZ_TEX_FACE_SDF faceSdfTexture
#define AZ_TEX_SHADOW_COLOR_LUT shadowColorLutTexture
#define AZ_TEX_ENVIRONMENT environmentTexture
#define AZ_TEX_TOON_RAMP toonRampTexture
#endif

// Low bit selects the primitive; upper bits address the immutable material table.
#define AZURE_SELECTED_PADDING 1U

#include "mesh_fragment_inputs.glsl"
#if defined(AZURE_OBJECT_SHADOW)
layout(location=15) flat in uint instanceObjectShadow;
layout(binding=29) uniform texture2D objectShadowDepth;
layout(binding=50) uniform texture2D referenceObjectVisibility;
layout(binding=51) uniform utexture2D referenceObjectIds;
#include "object_shadow.glsl"
vec2 objectShadowRecordPair(uint index) { return shadowBounds.values[index]; }
float spotShadowVisibility(uint index,vec3 position,vec3 normal) {
    ivec2 extent=textureSize(AZ_TEX_SHADOW,0)/8;
    ObjectShadowRecord record;
    if(!objectShadowLoadRecord(uint(extent.x*extent.y),index,record))return 1.0;
    return spotShadowPcf(objectShadowDepth,sharedDepthSampler,record,position,normal);
}
float materialObjectVisibility(vec3 surfaceNormal){
    if(camera.referenceControl.w!=0u&&AZURE_ALPHA_MODE!=2&&instanceObjectShadow!=0u){
        ivec2 extent=textureSize(referenceObjectVisibility,0);
        ivec2 pixel=ivec2(AZURE_FRAGMENT_COORD.xy);
        pixel.y=extent.y-1-pixel.y;
        if(all(greaterThanEqual(pixel,ivec2(0)))&&all(lessThan(pixel,extent))
            &&texelFetch(referenceObjectIds,pixel,0).r==instanceObjectShadow)
            return texelFetch(referenceObjectVisibility,pixel,0).g;
    }
    ivec2 extent=textureSize(AZ_TEX_SHADOW,0)/8;
    ObjectShadowRecord record;
    if(!objectShadowLoadRecord(uint(extent.x*extent.y),instanceObjectShadow,record))return 1.0;
    vec3 receiverPosition=objectShadowReceiverPosition(worldPosition,record.receiverSampling.xy,
        camera.screenReflectionWorldToClip,camera.cameraRight.xyz,camera.cameraUp.xyz,camera.clusterDepth.zw);
    vec3 receiverNormal=record.receiverSampling.z>.5?surfaceNormal:normalize(worldNormal);
    return objectShadowVisibility(objectShadowDepth,sharedDepthSampler,record,receiverPosition,receiverNormal,
        ivec2(AZURE_FRAGMENT_COORD.x,camera.clusterDepth.w-AZURE_FRAGMENT_COORD.y));
}
#else
float materialObjectVisibility(vec3 surfaceNormal){return 1.0;}
#endif

float materialCharacterVisibility(uint source,vec3 normal,float sceneVisibility,float mainShadow) {
    if(source==2u)return materialObjectVisibility(normal);
    return source==1u?mainShadow:source==3u?1.0:sceneVisibility;
}
layout(location = 0) out vec4 outputColor;
#if defined(AZURE_PROJECTED_HISTORY_LAYER)
vec4 outputNormal;
vec4 outputDisplayMask;
#else
layout(location = 1) out vec4 outputNormal;
#if !defined(AZURE_OPAQUE_SNAPSHOT)
layout(location=2) out vec4 outputDisplayMask;
#elif !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
layout(location=2) out vec4 outputSinglePassNormal;
layout(location=3) out vec4 outputSinglePassSsrResponse;
layout(location=4) out vec4 outputSinglePassSsrAmbient;
#endif
#endif

#include "material_scene_light.glsl"

#include "material_surface_profiles.glsl"
#include "material_projected_hair.glsl"
#if defined(AZURE_REUSE_PROBE_DIFFUSE_TEXEL)
#include "diffuse_environment_reuse.glsl"
#endif
vec2 directionToEquirectangular(vec3 direction) {
    const float pi = 3.14159265358979323846;
    vec3 normalizedDirection = normalize(direction);
    return vec2(
        atan(normalizedDirection.z, normalizedDirection.x)
            / (2.0 * pi) + 0.5,
        acos(clamp(normalizedDirection.y, -1.0, 1.0)) / pi);
}

vec3 decodePackedHairNormal(vec2 encodedNormal) {
    vec2 xy = vec2(
        encodedNormal.x * 2.0 - 1.0,
        1.0 - encodedNormal.y * 2.0);
    float z = sqrt(max(1.0 - dot(xy, xy), 0.001));
    return normalize(vec3(xy, z));
}

vec3 materialClassColor(uint materialClass) {
    const vec3 palette[10] = vec3[10](
        vec3(0.45, 0.45, 0.45),
        vec3(0.96, 0.58, 0.48),
        vec3(1.00, 0.78, 0.66),
        vec3(0.82, 0.20, 0.42),
        vec3(0.20, 0.58, 0.92),
        vec3(0.78, 0.82, 0.88),
        vec3(0.45, 0.92, 0.96),
        vec3(0.74, 0.34, 0.92),
        vec3(1.00, 0.32, 0.08),
        vec3(0.12, 0.78, 0.58));
    return palette[min(materialClass, 9U)];
}

float materialFeatureEnabled(uint feature) {
    return (AZURE_MATERIAL_FEATURES & feature) != 0U ? 1.0 : 0.0;
}

#include "material_diffuse_ramp.glsl"
#include "material_cascades.glsl"
#if defined(AZURE_SHADOW_HISTORY)
#include "shadow_history.glsl"
#endif
vec3 rgbToHsv(vec3 c){
    float hi=max(c.r,max(c.g,c.b)),lo=min(c.r,min(c.g,c.b)),chroma=hi-lo,h=0;
    if(chroma>1e-6){if(hi==c.r)h=(c.g-c.b)/chroma;else if(hi==c.g)h=2+(c.b-c.r)/chroma;else h=4+(c.r-c.g)/chroma;h=fract(h/6);}
    return vec3(h,hi>1e-6?chroma/hi:0,hi);
}
vec3 hsvToRgb(vec3 hsv){
    vec3 triangle=clamp(abs(fract(vec3(hsv.x)+vec3(0,2.0/3.0,1.0/3.0))*6-3)-1,0,1);
    return hsv.z*mix(vec3(1),triangle,clamp(hsv.y,0,1));
}
vec4 evaluateIrradianceVolume(vec3 position,vec3 normal,bool surfaceReceiver) {
    if(camera.irradianceDimensionsEnabled.w<.5)return vec4(0);
    uint queryFlags=uint(camera.irradianceDimensionsEnabled.w+.5);
    if((queryFlags&1u)==0u)return vec4(0);
    if(surfaceReceiver){
        vec2 pixel=irradianceQueryPixel(gl_FragCoord.xy,camera.clusterDepth.w,queryFlags);
        vec3 direction=vec3(1);
#if defined(AZURE_IRRADIANCE_CLIPMAP)
        if((queryFlags&4u)!=0u)direction=irradianceCells[1].xyz+irradianceCells[2].xyz+irradianceCells[3].xyz;
#endif
        position=irradianceQueryPosition(position,normal,pixel,camera.irradianceParameters.yzw,direction);
    }
#if defined(AZURE_IRRADIANCE_CLIPMAP)
    vec4 parameters[13];for(int i=0;i<13;++i)parameters[i]=irradianceCells[i];
    IrradianceClipmapResult result=evaluateIrradianceClipmap(irradianceClipmapTextures,parameters,position);
    vec4 basis=vec4(normal,1);
    return vec4(max(vec3(dot(result.coefficients[0],basis),dot(result.coefficients[1],basis),
        dot(result.coefficients[2],basis)),vec3(0))*camera.irradianceParameters.x,1);
#else
    return evaluateIrradianceGrid(position,normal,camera.irradianceOriginSpacing,
        ivec3(camera.irradianceDimensionsEnabled.xyz),camera.irradianceParameters.x,(queryFlags&8u)!=0u);
#endif
}

float authoredFaceGeometryMask(sampler2D mask, vec2 uv) {
    vec2 baseExtent=vec2(textureSize(mask,0));
    vec2 dx=azurePrimaryDx(uv)*baseExtent;
    vec2 dy=azurePrimaryDy(uv)*baseExtent;
    float footprintSquared=max(dot(dx,dx),dot(dy,dy));
    float lod=0.5*log2(max(footprintSquared,1e-12))-1.0;
    int level=int(clamp(floor(lod+0.5),0.0,float(textureQueryLevels(mask)-1)));
    ivec2 extent=textureSize(mask,level);
    vec2 texel=clamp(uv,vec2(0),vec2(1))*vec2(extent)-0.5;
    ivec2 origin=ivec2(floor(texel));
    ivec2 lo=clamp(origin,ivec2(0),extent-1);
    ivec2 hi=clamp(origin+1,ivec2(0),extent-1);
    vec2 weight=fract(texel);
    float bottom=mix(texelFetch(mask,lo,level).g,texelFetch(mask,ivec2(hi.x,lo.y),level).g,weight.x);
    float top=mix(texelFetch(mask,ivec2(lo.x,hi.y),level).g,texelFetch(mask,hi,level).g,weight.x);
    return mix(bottom,top,weight.y);
}

float dualFaceRampCoordinate(vec3 direction, vec3 normal, out vec4 distanceSample, float geometryMask) {
    mat3 headFrame=mat3(instanceFaceFrame);
    vec3 localLight=transpose(headFrame)*direction;
    vec3 localCamera=transpose(headFrame)*(-camera.cameraForward.xyz);
    distanceSample=textureLod(AZ_TEX_FACE_SDF,faceSdfSampleUv(textureCoordinate,localLight.x),0.0);
    return faceSdfRampCoordinate(distanceSample,geometryMask,localLight,localCamera,
        dot(normal,direction),material.hairParameters.xyz);
}

#include "unlit_surface_sample.glsl"
#include "unlit_opaque.glsl"
#include "unlit_blend.glsl"
#include "surface_radiance.glsl"
#include "npr_detail.glsl"
#if defined(AZURE_VIEW_FOG)
#include "view_fog_material.glsl"
#else
#include "material_composition.glsl"
#if defined(AZURE_OPAQUE_RADIANCE)
#include "opaque_radiance.glsl"
#endif
void main()
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) || (defined(AZURE_SURFACE_RADIANCE_REUSE) && !defined(AZURE_OPAQUE_SNAPSHOT))
    [[maximally_reconverges]]
#endif
{
#if defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
    bool deferScreenRim = false;
#elif !defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_GEOMETRY_SAMPLES)
    // Only replay an additive overlay where resolve discarded its snapshot color.
    if (AZURE_ALPHA_MODE == 2 && material.alphaCutoff < 0.0) {
        float receiver = texelFetch(opaqueSceneColor, ivec2(AZURE_FRAGMENT_COORD.xy), 0).a;
        if (receiver != -0.25 && receiver != 1.25 && receiver != 2.25) discard;
    }
#endif
#if defined(AZURE_OPAQUE_RADIANCE) && !defined(AZURE_OPAQUE_SNAPSHOT)
    if (writeOpaqueSurface()) return;
#endif
#if defined(AZURE_FACE_RECEIVER_DEPTH)
    gl_FragDepth = gl_FragCoord.z;
#endif
    azurePreparePrimaryUv(textureCoordinate);
    // Snapshot depth cannot establish coverage for a separate alpha texture.
    // Let its own cutout and the main depth attachment decide visibility.
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_INDEPENDENT_COVERAGE)
    if(!azureOrdinaryOpaque && AZURE_ALPHA_MODE==1 && material.nodeOpacity==1.0){
        ivec2 depthPixel=ivec2(AZURE_FRAGMENT_COORD.xy),depthExtent=textureSize(overlaySceneDepth,0);
        bool depthInside=all(greaterThanEqual(depthPixel,ivec2(0)))&&all(lessThan(depthPixel,depthExtent));
        float opaqueDepth=depthInside?texelFetch(overlaySceneDepth,depthPixel,0).r:0.0;
        float fragmentDepth=dot(worldPosition-camera.cameraPosition.xyz,camera.cameraForward.xyz);
        bool finiteDepth=!any(isnan(vec2(opaqueDepth,fragmentDepth)))&&!any(isinf(vec2(opaqueDepth,fragmentDepth)));
        float depthMargin=1.e-4*max(1.0,max(abs(opaqueDepth),abs(fragmentDepth)));
        bool depthHidden=depthInside&&finiteDepth&&opaqueDepth>0.0&&opaqueDepth<100000.0&&fragmentDepth>opaqueDepth+depthMargin;
        uint depthVisible=(!depthHidden&&!gl_HelperInvocation)?1u:0u;
        uint quadDepthVisible=subgroupQuadBroadcast(depthVisible,0u)|subgroupQuadBroadcast(depthVisible,1u)|subgroupQuadBroadcast(depthVisible,2u)|subgroupQuadBroadcast(depthVisible,3u);
        if(quadDepthVisible==0u)discard;
    }
#endif
    prepareShadowReceiver();
#if defined(AZURE_SURFACE_RADIANCE_REUSE) && defined(AZURE_OPAQUE_SNAPSHOT)
    outputRadianceA=vec4(0);outputRadianceB=vec4(0);outputRadianceC=vec4(0);outputRadianceIdentity=uvec4(0xffffffffu);
#endif
    vec2 alphaUvDx=vec2(0),alphaUvDy=vec2(0);
#if defined(AZURE_GEOMETRY_SAMPLES)
    alphaUvDx=azurePrimaryDx(textureCoordinate);alphaUvDy=azurePrimaryDy(textureCoordinate);
#else
    if((AZURE_MATERIAL_FEATURES&0x40000000U)!=0U){alphaUvDx=azurePrimaryDx(textureCoordinate);alphaUvDy=azurePrimaryDy(textureCoordinate);}
#endif
#if defined(AZURE_REFERENCE_MATERIAL_UV)
    alphaUvDx=azurePrimaryUvDx;alphaUvDy=azurePrimaryUvDy;
#endif
    if(azureHairPixelIntegral){
    projectedHairUvDx=azurePrimaryDx(textureCoordinate);projectedHairUvDy=azurePrimaryDy(textureCoordinate);
    projectedHairNormalDx=dFdx(worldNormal);projectedHairNormalDy=dFdy(worldNormal);
    projectedHairTangentDx=dFdx(worldTangent);projectedHairTangentDy=dFdy(worldTangent);
    projectedHairPositionDx=dFdx(worldPosition);projectedHairPositionDy=dFdy(worldPosition);
    }
    if (AZURE_ALPHA_MODE != 2 && !azureNodeOpacityCovered(opacityCoordinate,material.nodeOpacity)) discard;
    bool eyeRadial=AZURE_MATERIAL_CLASS==6U&&materialFeatureEnabled(131072U)>.5;
    bool framedEye=eyeRadial && materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].y>.5;
    vec4 projectedEyeMatcap=vec4(0);
    EyeSurfaceProfile eyeProfile;
    CharacterEyeCoordinates eyeCoordinates;
#if defined(AZURE_GEOMETRY_SAMPLES)
    vec4 baseColor=textureGrad(AZ_TEX_BASE_COLOR,textureCoordinate,alphaUvDx*.25,alphaUvDy*.25);
#elif defined(AZURE_MSAA_SHARED_LIGHTING)
    // Integrate the same primary color samples as the sample-rate path.
    // Use the covered lanes only, including at silhouettes and depth edges.
    vec2 coveredDx = azurePrimaryDx(textureCoordinate) * .25;
    vec2 coveredDy = azurePrimaryDy(textureCoordinate) * .25;
    uint activeSamples = uint(gl_SampleMaskIn[0]) & 15u;
    vec4 baseColor = vec4(0);
    int tapCount = bitCount(activeSamples);
    while (activeSamples != 0u) {
        int tap = findLSB(activeSamples);
        vec2 uv = interpolateAtSample(textureCoordinate, tap);
        baseColor += textureGrad(AZ_TEX_BASE_COLOR, uv, coveredDx, coveredDy);
        activeSamples &= activeSamples - 1u;
    }
    baseColor = tapCount > 0 ? baseColor / float(tapCount)
                             : textureGrad(AZ_TEX_BASE_COLOR, textureCoordinate, coveredDx, coveredDy);
#else
    vec4 baseColor = azureSamplePrimaryUv(AZ_TEX_BASE_COLOR,textureCoordinate);
#if defined(AZURE_HAIR_PRIMARY_MIP)
    baseColor.rgb=selectProjectedHairPrimaryMip(AZ_TEX_BASE_COLOR,textureCoordinate,baseColor,0).rgb;
#endif
#endif
#if !defined(AZURE_INDEPENDENT_COVERAGE)
    if(AZURE_ALPHA_MODE==1&&(AZURE_MATERIAL_FEATURES&0x40000000U)!=0U)
        baseColor.a=azureTemporalMaskAlpha(AZ_TEX_BASE_COLOR,textureCoordinate,alphaUvDx,alphaUvDy);
#endif
    if(AZURE_ALPHA_MODE==2&&(AZURE_MATERIAL_FEATURES&0x40000000U)!=0U)
#if defined(AZURE_GEOMETRY_SAMPLES)
        baseColor.a=azureTemporalMaskAlpha(AZ_TEX_BASE_COLOR,textureCoordinate,alphaUvDx,alphaUvDy);
#else
        baseColor.a=azureTemporalBlendAlpha(AZ_TEX_BASE_COLOR,textureCoordinate,alphaUvDx,alphaUvDy,
            vec2(camera.cameraRight.w,camera.cameraUp.w));
#endif
    if(eyeRadial) {
        eyeProfile=loadEyeSurfaceProfile(material.materialPadding>>1U);
        vec2 originalUv=textureCoordinate*eyeProfile.uvScaleOffset.xy+eyeProfile.uvScaleOffset.zw;
        mat3 worldToView=transpose(mat3(camera.cameraRight.xyz,camera.cameraUp.xyz,-camera.cameraForward.xyz));
        eyeCoordinates=characterEyeCoordinates(originalUv,camera.cameraPosition.xyz-worldPosition,
            worldNormal,worldTangent,worldToView,eyeProfile.shape.x,eyeProfile.shape.y);
        if (framedEye) {
            vec2 baseUv=eyeCoordinates.baseUv;
            vec2 baseExtent=vec2(textureSize(AZ_TEX_BASE_COLOR,0));
            float baseLod=azureAxisDiagonalMipLod(dFdxFine(baseUv)*baseExtent,dFdyFine(baseUv)*baseExtent);
            baseColor=textureLod(AZ_TEX_BASE_COLOR,baseUv,floor(baseLod+.5));
            mat2 footprint=projectedMatcapGradients(originalUv,worldNormal,worldTangent,worldToView,
                eyeProfile.shape.y,eyeCoordinates.matcapUv);
            projectedEyeMatcap=textureGrad(AZ_TEX_MATCAP,eyeCoordinates.matcapUv,footprint[0],footprint[1]);
        } else {
            baseColor=texture(AZ_TEX_BASE_COLOR,eyeCoordinates.baseUv);
        }
    }
    bool eyeNpr = eyeRadial && AZURE_VIEW_SCENE_LIGHTING && AZURE_NPR_LIGHTING > .5
        &&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].w>.5;
    bool multiplyComposite = materialFeatureEnabled(32768U) > 0.5;
    bool overlayMaterial = (AZURE_MATERIAL_CLASS == 7U
        && materialFeatureEnabled(16U) > 0.5) || multiplyComposite;
    bool browOverlay = overlayMaterial
        && materialFeatureEnabled(64U) > 0.5;
    if (browOverlay) {
        // M_Common_Brow samples Face-D directly; the card geometry and its
        // authored UVs provide the shape without a separate brow mask.
        float basePower = max(material.featureParameters.w, 0.001);
        baseColor.rgb = clamp(
            pow(max(baseColor.rgb, vec3(0.0)), vec3(basePower)),
            vec3(0.0),
            vec3(1.0));
    }
    float platformMask = clamp(material.showcasePlatform, 0.0, 1.0);
    float platformRadius = length(textureCoordinate - vec2(0.5)) * 2.0;
    float contactShadow = 1.0 - smoothstep(0.10, 0.62, platformRadius);
    float platformRing = smoothstep(0.68, 0.98, platformRadius);
    float showcasePreset = floor(camera.showcaseParameters.x + 0.5);
    vec3 platformPresetTint = vec3(1.0);
    if (showcasePreset == 1.0) {
        platformPresetTint = vec3(0.72, 0.76, 0.77);
    } else if (showcasePreset == 2.0) {
        platformPresetTint = vec3(1.16, 1.14, 1.10);
    }
    baseColor.rgb *= mix(
        vec3(1.0),
        mix(vec3(0.52), vec3(1.08), platformRing)
            * mix(vec3(1.0), vec3(0.60), contactShadow)
            * platformPresetTint,
        platformMask);
    if (showcasePreset == 1.0 && platformMask > 0.0) {
        float signalRing = smoothstep(0.72, 0.75, platformRadius)
            * (1.0 - smoothstep(0.78, 0.81, platformRadius));
        float tickAngle = atan(
            textureCoordinate.y - 0.5,
            textureCoordinate.x - 0.5);
        float ticks = smoothstep(0.78, 0.94, abs(cos(tickAngle * 12.0)));
        baseColor.rgb += vec3(0.34, 0.105, 0.012)
            * signalRing * ticks * platformMask;
    }
#if defined(AZURE_INDEPENDENT_COVERAGE)
    // Coverage has its own dimensions, mip chain and sampler. Base alpha stays
    // available to material color calculations independently of the cutout.
#if defined(AZURE_GEOMETRY_SAMPLES)
    float coverageAlpha=textureGrad(AZ_TEX_METALLIC_ROUGHNESS,textureCoordinate,alphaUvDx*.25,alphaUvDy*.25).a;
#else
    float coverageAlpha=azureSampleCoverageAlpha(AZ_TEX_METALLIC_ROUGHNESS,textureCoordinate,AZURE_MATERIAL_FEATURES);
#endif
    if((AZURE_MATERIAL_FEATURES&0x40000000U)!=0U)
        coverageAlpha=azureTemporalMaskAlpha(AZ_TEX_METALLIC_ROUGHNESS,textureCoordinate,alphaUvDx,alphaUvDy);
    if (AZURE_ALPHA_MODE == 1 && coverageAlpha < material.alphaCutoff) {
#else
    if (AZURE_ALPHA_MODE == 1 && baseColor.a < material.alphaCutoff) {
#endif
        discard;
    }

    vec3 geometricNormal = normalize(worldNormal);
    if (!gl_FrontFacing) {
        geometricNormal = -geometricNormal;
    }
#if defined(AZURE_PROJECTED_HISTORY_LAYER)
    if(azureWriteUnlitBlendBeauty(baseColor,geometricNormal,platformMask,vec3(0),1.0))return;
    discard;
#endif
#if defined(AZURE_SURFACE_RADIANCE_REUSE) && !defined(AZURE_OPAQUE_SNAPSHOT)
#if defined(AZURE_SURFACE_RADIANCE_FAST)
    if(!azureWriteSurfaceRadiance(geometricNormal))discard;return;
#else
    if(azureWriteSurfaceRadiance(geometricNormal))return;
#endif
#endif
    if(azureWritePlainUnlitBeauty(baseColor,geometricNormal,platformMask))return;
#if !defined(AZURE_OPAQUE_SNAPSHOT)
    if(azureWriteUnlitBlendBeauty(baseColor,geometricNormal,platformMask,vec3(0),1.0))return;
#endif
    vec3 tangent = normalize(
        worldTangent.xyz
        - geometricNormal * dot(geometricNormal, worldTangent.xyz));
    vec3 bitangent = normalize(cross(geometricNormal, tangent)) * worldTangent.w;
    mat3 tangentToWorld = mat3(tangent, bitangent, geometricNormal);
    vec4 normalSample=azureSamplePrimaryUv(AZ_TEX_NORMAL,textureCoordinate);
    vec3 sampledNormal = normalSample.xyz * 2.0 - 1.0;
    vec4 normalFlags = materialSurfaceProfiles.profiles[material.materialPadding >> 1U].rows[22];
    if (normalFlags.z > .5) sampledNormal = azureDecodeNormalXY(sampledNormal.xy, normalFlags.w);
    bool normalTexturePresent = normalFlags.x < .5;
    vec3 shadedNormal = normalTexturePresent?normalize(tangentToWorld * sampledNormal):geometricNormal;
    vec4 hairData =
#if defined(AZURE_GEOMETRY_SAMPLES)
        true
#else
        azureHairPixelIntegral&&(AZURE_MATERIAL_FEATURES&0x80800000U)==0x80800000U
#endif
        ?textureGrad(AZ_TEX_HAIR_DATA,textureCoordinate,projectedHairUvDx*.25,projectedHairUvDy*.25)
        :sampleProjectedHairPrimaryMip(AZ_TEX_HAIR_DATA,textureCoordinate,1);
    float hairActive = AZURE_MATERIAL_CLASS==3U ? materialFeatureEnabled(2U) : 0.0;
    bool projectedHair=hairActive>0.0&&materialFeatureEnabled(65536U)>.5;
    bool strandDiffuse=projectedHair
        &&loadProjectedHairSurfaceProfile(material.materialPadding>>1U).secondaryColor.w>.5;
    uint projectedHairFlags=uint(materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].w+.5);
    bool projectedLighting = strandDiffuse && AZURE_VIEW_SCENE_LIGHTING && AZURE_NPR_LIGHTING > .5
        &&(projectedHairFlags&3U)!=0U;
    float projectedDiffuseScale=projectedHair
        ?loadProjectedHairSurfaceProfile(material.materialPadding>>1U).objectX.w:1.0;
    float hairBasePeak = max(
        max(baseColor.r, baseColor.g),
        max(baseColor.b, 0.001));
    vec3 hairBaseHue = baseColor.rgb / hairBasePeak;
    vec3 hairBaseNormal = normalize(
        tangentToWorld * decodePackedHairNormal(hairData.rg));
    shadedNormal = normalize(mix(
        shadedNormal,
        hairBaseNormal,
        hairActive * 0.14));
    if(projectedHair) {
        ProjectedHairProfile p=loadProjectedHairSurfaceProfile(material.materialPadding>>1U);
        shadedNormal=projectedHairNormal(hairData.rg,p.edgeNormalDirection.w,p.objectY.w)*(gl_FrontFacing?1.0:-1.0);
    }

    if(eyeRadial)shadedNormal=eyeCoordinates.lightingNormal;

    vec4 packedMaterial = azureSamplePrimaryUv(AZ_TEX_METALLIC_ROUGHNESS,textureCoordinate);
    float physicalAo=mix(1.0,packedMaterial.r,materialFeatureEnabled(128U));
    vec4 specularEmissive = azureSamplePrimaryUv(AZ_TEX_SPECULAR_EMISSIVE,textureCoordinate);
    float styleStrength = camera.renderingParameters.y;
    float diffuseBandThreshold = camera.renderingParameters.z;
    bool sceneCharacter = AZURE_VIEW_SCENE_LIGHTING
        && sceneCharacterSurface(AZURE_MATERIAL_CLASS,(azureLitSurface?2U:material.materialProfileVersion));
    if(sceneCharacter && diffuseBandThreshold<0.0)diffuseBandThreshold=.40;
    float bandEnabled = step(0.0, diffuseBandThreshold);
    bool bakedDiffuse = normalFlags.y < 0.0;
    float styleMask = bakedDiffuse ? 0.0 : smoothstep(
        0.08,
        0.62,
        azureSamplePrimaryUv(AZ_TEX_STYLE_MASK,textureCoordinate).r)
        * styleStrength;
    if(materialFeatureEnabled(2048U)>0.5 || materialFeatureEnabled(8192U)>.5)styleMask=0.0;
    // In an XY map, B and A have no defined relation to the length of the filtered normal.
    float normalLength = normalFlags.z > .5 ? 1.0 : normalSample.a;
    float roughness = filteredMaterialRoughness(packedMaterial.g, normalLength,
                                                dFdx(shadedNormal), dFdy(shadedNormal));
#if defined(AZURE_OPAQUE_SNAPSHOT)
    if(azureWriteUnlitBlendBeauty(baseColor,geometricNormal,platformMask,shadedNormal,roughness))return;
#endif
    float metallic = clamp(packedMaterial.b, 0.0, 1.0);
    float specularLevel = clamp(specularEmissive.a, 0.0, 1.0);
    if(AZURE_MATERIAL_CLASS==0U||AZURE_MATERIAL_CLASS==4U||AZURE_MATERIAL_CLASS==5U) {
        vec2 inputProfile=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[5].zw;
        specularLevel=clamp((inputProfile.x>.5?packedMaterial.a:specularEmissive.a)*inputProfile.y,0.0,1.0);
    }
    // Character surface classes use authored packed maps from several source
    // conventions. Keep dielectric surfaces physically bounded while leaving
    // the dedicated Metal class untouched.
    if (AZURE_MATERIAL_CLASS == 1U || AZURE_MATERIAL_CLASS == 2U) {
        metallic = min(metallic, 0.015);
        roughness = max(roughness, AZURE_MATERIAL_CLASS == 2U ? 0.58 : 0.52);
        specularLevel = min(specularLevel, AZURE_MATERIAL_CLASS == 2U ? 0.22 : 0.32);
    } else if (AZURE_MATERIAL_CLASS == 3U) {
        metallic = min(metallic, 0.04);
        roughness = max(roughness, 0.44);
        specularLevel = min(specularLevel, 0.30);
    } else if (AZURE_MATERIAL_CLASS == 6U) {
        metallic = 0.0;
    }
    if(strandDiffuse)metallic=0.0;
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_OPAQUE_SNAPSHOT)
    int qaEffectMode = azureOrdinaryOpaque?0:int(floor((azureLitSurface?0.0:camera.qaParameters.y) + 0.5));
    bool qaEffectDisabled = azureOrdinaryOpaque?false:camera.qaParameters.z < 0.5;
#else
    int qaEffectMode = int(floor((azureLitSurface?0.0:camera.qaParameters.y) + 0.5));
    bool qaEffectDisabled = camera.qaParameters.z < 0.5;
#endif
#if defined(AZURE_OPAQUE_SNAPSHOT)
    // SSR radiance sources retain complete lighting under specular diagnostics.
    if (AZURE_VIEW_SSR_ACTIVE) {
        qaEffectMode = 0;
        qaEffectDisabled = false;
    }
#endif
    bool nprDiffuse = AZURE_VIEW_SCENE_LIGHTING && materialFeatureEnabled(524288U) > .5
        &&!(qaEffectMode==1&&qaEffectDisabled);
    if(nprDiffuse) {
        float normalSource=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[3].z;
        if(normalSource>1.5) {
#if defined(AZURE_OPAQUE_SNAPSHOT)
            discard;
#else
            vec4 clip=camera.screenReflectionWorldToClip*vec4(worldPosition,1);
            if(clip.w>0) {
                ivec2 extent=textureSize(overlaySceneDepth,0);
                ivec2 pixel=ivec2(floor((clip.xy/clip.w*.5+.5)*vec2(extent)));
                if(all(greaterThanEqual(pixel,ivec2(0)))&&all(lessThan(pixel,extent))) {
                    vec4 surface=texelFetch(overlaySceneDepth,pixel,0);
                    if(!any(isnan(surface))&&!any(isinf(surface))&&surface.r>0&&surface.r<100000)
                        shadedNormal=decodeReflectionSurfaceNormal(surface);
                }
            }
#endif
        } else if(normalSource>.5) {
            vec3 offset=worldPosition-instanceFaceFrame[3].xyz;
            shadedNormal=normalize(vec3(offset.x,1.0/16384.0,offset.z));
        }
    }
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    vec4 lightingInputs=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[21];
    uint environmentSources=azureLitSurface?azureEnvironmentSources:uint(lightingInputs.y+.5);
    uint reflectionLayerPlusOne=environmentSources>>3U;
    bool globalDiffuseEnvironment=(environmentSources&1U)!=0U;
    bool globalReflectionEnvironment=(environmentSources&2U)!=0U;
    float globalEnvironmentIntensity=environmentSources!=0U&&lightingInputs.z>=0.0
        ?lightingInputs.z:camera.clusterLighting.y;
    bool objectMainShadow=azureLitSurface?azureObjectShadow!=0U:lightingInputs.w>.5;
    bool characterLightReceiver=sceneCharacter||nprDiffuse||objectMainShadow;
#endif
    vec3 lightDirection = showcasePreset == 1.0
        ? normalize(vec3(0.62, 0.68, 0.38))
        : normalize(vec3(0.48, 0.82, 0.32));
    if (camera.mainLightDirection.w > 0.5) lightDirection = camera.mainLightDirection.xyz;
    vec3 sceneShadowDirection=lightDirection;
    bool independentNprMain=false;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    if (characterLightReceiver && AZURE_VIEW_SCENE_LIGHTING
#else
    if ((sceneCharacter || nprDiffuse) && AZURE_VIEW_SCENE_LIGHTING
#endif
        &&camera.nprLightingParameters.y>=0&&camera.nprLightingParameters.y<camera.clusterGrid.w){
        ClusterLight characterMain=sceneLightData.lights[uint(camera.nprLightingParameters.y)];
        // The shared surface key already has its exact host-authored direction.
        independentNprMain=characterMain.directionOuter.w<.5;
        if(independentNprMain)lightDirection=-characterMain.directionOuter.xyz;
    }
    vec3 fillDirection = showcasePreset == 1.0
        ? normalize(vec3(-0.48, 0.24, -0.64))
        : normalize(vec3(-0.62, 0.34, -0.48));
    vec3 viewDirection = normalize(camera.cameraPosition.xyz - worldPosition);
    vec3 halfDirection = characterDirectHalf(lightDirection, viewDirection);
    vec3 reflectionDirection = reflect(-viewDirection, shadedNormal);
    float diffuse = max(dot(shadedNormal, lightDirection), 0.0);
    float fillDiffuse = max(dot(shadedNormal, fillDirection), 0.0);
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    float shadowVisibility = objectMainShadow?materialObjectVisibility(shadedNormal)
        :sampleShadowMap(max(dot(geometricNormal, sceneShadowDirection),0.0));
    if (qaEffectMode == 2 && qaEffectDisabled && !objectMainShadow) {
#else
    float shadowVisibility =
#if defined(AZURE_SHADOW_HISTORY)
        azureSampleShadowHistory(max(dot(geometricNormal, sceneShadowDirection),0.0));
#else
        sampleShadowMap(max(dot(geometricNormal, sceneShadowDirection),0.0));
#endif
    if (qaEffectMode == 2 && qaEffectDisabled) {
#endif
        shadowVisibility = 1.0;
    }
    // Surface cascades have one explicit light owner. An independent character
    // key retains object visibility and cannot borrow another light's cascade.
    float nprMainShadowVisibility=independentNprMain?1.0:shadowVisibility;
    float keyVisibility = mix(
        1.0,
        shadowVisibility,
        showcasePreset == 1.0 ? 0.88 : 0.72);
    if (AZURE_MATERIAL_CLASS == 2U) {
        keyVisibility = max(keyVisibility, 0.84);
    } else if (AZURE_MATERIAL_CLASS == 1U) {
        keyVisibility = max(keyVisibility, 0.58);
    }
    vec3 keyColor = vec3(1.04, 0.98, 0.94);
    vec3 fillColor = vec3(0.58, 0.76, 1.0);
    vec3 rimColor = vec3(0.20, 0.34, 0.52);
    if (showcasePreset == 1.0) {
        keyColor = vec3(1.04, 0.98, 0.90);
        fillColor = vec3(0.38, 0.53, 0.61);
        rimColor = vec3(0.20, 0.55, 0.64);
    } else if (showcasePreset == 2.0) {
        keyColor = vec3(1.0);
        fillColor = vec3(0.72, 0.78, 0.85);
        rimColor = vec3(0.62, 0.68, 0.74);
    }
    float specularPower = mix(96.0, 6.0, roughness);
    float specularLobe = pow(
        max(dot(shadedNormal, halfDirection), 0.0),
        specularPower);
    vec4 nprParameters=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[0];
    vec4 rampProfile=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[4];
    float aoSource=nprParameters.z;
    float nprBaseAo=aoSource>1.5?packedMaterial.r:aoSource>.5?baseColor.a:1.0;
    bool specularRamp=nprDiffuse&&abs(rampProfile.w)>.5
        &&(AZURE_MATERIAL_CLASS==0U||AZURE_MATERIAL_CLASS==4U||AZURE_MATERIAL_CLASS==5U);
    vec3 f0 = mix(vec3(dielectricF0(specularLevel)), baseColor.rgb, metallic);
    vec3 rampReflectance=f0,rampSample=vec3(1);
    float rampSpecularLobe=0;
    if(specularRamp){
        SpecularRampCoordinates coordinates=specularRampCoordinates(shadedNormal,viewDirection,
            -camera.cameraForward.xyz,lightDirection,clamp(packedMaterial.g,0,1),metallic,
            mix(nprMainShadowVisibility,1.0,camera.nprGainFloor.z),rampProfile.z);
        vec2 uv=coordinates.uv;if(rampProfile.w<0)uv.y=1.0-uv.y;
        rampSample=textureLod(AZ_TEX_MATCAP,uv,0).rgb;rampSpecularLobe=coordinates.lobe;
        f0=specularRampEnvironment(f0,rampSample,rampProfile.z);
    }
    if(strandDiffuse)f0=vec3(0);
    float normalDotView = clamp(dot(shadedNormal, viewDirection), 0.0, 1.0);
    bool microfacetSurface = AZURE_MATERIAL_CLASS == 0U || AZURE_MATERIAL_CLASS == 4U
        || AZURE_MATERIAL_CLASS == 5U || AZURE_MATERIAL_CLASS == 9U;
    vec3 fresnel =
        f0 + (1.0 - f0) * pow(1.0 - normalDotView, 5.0);
    if(strandDiffuse)fresnel=vec3(0);
    bool fittedEnvironment = AZURE_VIEW_SCENE_LIGHTING && camera.clusterLighting.w > .5
        &&AZURE_MATERIAL_CLASS==0U;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    fittedEnvironment=fittedEnvironment||(environmentSources&4U)!=0U;
#endif
    float environmentRoughness=roughness;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    // Authored roughness and discrete probe levels belong to the fitted view-ramp path.
    bool viewRampLayer=nprDiffuse && reflectionLayerPlusOne!=0U && (environmentSources&4U)!=0U
        && materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[1].w==1.0;
    if(viewRampLayer)environmentRoughness=clamp(packedMaterial.g,0.0,1.0);
#endif
    vec3 environmentResponse=fittedEnvironment
        ?ggxMultiscatterEnvironment(specularRamp?f0:mix(vec3(.04),baseColor.rgb,metallic),environmentRoughness,normalDotView)
        :fresnel;
    vec3 diffuseColor = baseColor.rgb * (1.0 - metallic) * projectedDiffuseScale;
    vec3 environmentDiffuse = textureLod(
        AZ_TEX_ENVIRONMENT,
        directionToEquirectangular(shadedNormal),
        6.0).rgb;
    // Prefiltered specular: sample the HDR environment mip chain by
    // roughness (mip 0 is the sharp sun, higher mips are prefiltered).
    float envMipCount = 7.0;
    float specularMip = clamp(roughness * (envMipCount - 1.0), 0.0, envMipCount - 1.0);
    vec3 environmentSpecular = textureLod(AZ_TEX_ENVIRONMENT,
        directionToEquirectangular(reflectionDirection),
        specularMip).rgb;
    environmentSpecular = mix(
        environmentSpecular,
        vec3(0.18, 0.22, 0.26),
        roughness * roughness * 0.65);
    // Directional environment irradiance: upward and horizon-facing normals
    // receive the authored sky color while occluded/downward surfaces retain
    // a controlled floor instead of collapsing to black.
    vec3 ambientDiffuse =
        diffuseColor * (vec3(0.32) + environmentDiffuse * 0.82);
    float environmentLuminance = dot(
        environmentDiffuse, vec3(0.2126, 0.7152, 0.0722));
    vec3 hairAmbientDiffuse = diffuseColor
        * (0.42 + min(environmentLuminance, 0.80) * 0.26);
    ambientDiffuse = mix(ambientDiffuse, hairAmbientDiffuse, hairActive);
    // Endfield is a key-light presentation, not a flat HDRI preview. Keep
    // the sky directional, but leave enough energy headroom for the fixed
    // world-space key and real-time shadow map to create readable turns.
    ambientDiffuse *= showcasePreset == 1.0 ? 0.85 : 1.0;
    float platformAmbientVisibility = mix(
        1.0,
        mix(0.44, 1.0, shadowVisibility),
        platformMask);
    ambientDiffuse *= platformAmbientVisibility;
    vec3 ambientSpecular =
        environmentSpecular * fresnel * mix(0.70, 0.20, roughness);
    ambientSpecular +=
        baseColor.rgb * metallic * mix(0.06, 0.015, roughness);
    float toonEnabled = qaEffectMode == 1 && qaEffectDisabled
        ? 0.0
        : bandEnabled;
    float toonWeight = clamp(toonEnabled * material.styleParameters.x, 0.0, 1.0);
    float rampThresholdOffset = 0.40 - max(diffuseBandThreshold, 0.0);
    float rampCoordinate = clamp(
        diffuse + rampThresholdOffset
            - styleMask * mix(0.04, 0.13, material.styleParameters.y),
        0.0,
        1.0);
    vec4 faceSdfSample = vec4(0.0);
    float faceSdfEligible = AZURE_MATERIAL_CLASS == 2U
        ? materialFeatureEnabled(4U)
        : 0.0;
    float faceSdfEnabled = camera.faceSdfParameters.x
        * instanceFaceDirection.w
        * faceSdfEligible;
    if (qaEffectMode == 8 && qaEffectDisabled) {
        faceSdfEnabled = 0.0;
    }
    if (faceSdfEnabled > 0.0) {
        faceSdfSample = azureSamplePrimaryUv(AZ_TEX_FACE_SDF,textureCoordinate);
    }
    float faceCoordinate = camera.faceSdfParameters.w > 0.5
        ? 1.0 - faceSdfSample.r
        : faceSdfSample.r;
    float lateralLight = instanceFaceDirection.x;
    float frontLight = max(-instanceFaceDirection.z, 0.0);
    // Crossing the head-local lateral axis must not switch the mirrored SDF
    // in one frame. Use a broad angular window so the lit-side transition
    // remains continuous at normal turntable speed.
    float faceSideBlend = smoothstep(-0.60, 0.60, lateralLight);
    float orientedCoordinate = mix(
        1.0 - faceCoordinate,
        faceCoordinate,
        faceSideBlend);
    float faceThreshold = clamp(
        camera.faceSdfParameters.y
            - frontLight * 0.34
            + (1.0 - abs(lateralLight)) * 0.04,
        0.08,
        0.92);
    float faceSoftness = max(camera.faceSdfParameters.z, 0.18);
    float faceIllumination = smoothstep(
        faceThreshold - faceSoftness,
        faceThreshold + faceSoftness,
        orientedCoordinate);
    float faceSdfWeight = faceSdfEnabled * faceSdfSample.a * 0.82;
    rampCoordinate = mix(
        rampCoordinate,
        mix(0.44, 0.74, faceIllumination),
        faceSdfWeight);
    bool dualFaceSdf=faceSdfEnabled>0.0 && materialFeatureEnabled(2048U)>0.5;
    bool signedMainRamp=false;
    if(eyeNpr){
        vec3 eyeLight=lightDirection;
        if(materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].y>.5){
            vec3 side=instanceFaceFrame[0].xyz,front=instanceFaceFrame[2].xyz;
            vec3 projected=side*dot(eyeLight,side)+front*dot(eyeLight,front);
            if(dot(projected,projected)>1e-12)eyeLight=normalize(projected);
        }
        signedMainRamp=true;
        rampCoordinate=characterMainRampCoordinate(shadedNormal,eyeLight,0);
    }
    if(materialFeatureEnabled(524288U)>.5&&!dualFaceSdf) {
        vec4 rampInput=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[1];
        signedMainRamp=rampInput.y>.5;
        if(signedMainRamp)rampCoordinate=characterMainRampCoordinate(shadedNormal,lightDirection,rampInput.z);
    }
    vec3 faceLightingNormal=shadedNormal;
    float faceSdfGeometryMask=0.0;
    if(dualFaceSdf) {
        toonWeight=qaEffectMode==1 && qaEffectDisabled?0.0:1.0;
        bool authoredMaskMip=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[20].z>.5;
        faceSdfGeometryMask=authoredMaskMip?authoredFaceGeometryMask(AZ_TEX_STYLE_MASK,textureCoordinate)
            :textureLod(AZ_TEX_STYLE_MASK,textureCoordinate,0.0).g;
        rampCoordinate=dualFaceRampCoordinate(lightDirection,shadedNormal,faceSdfSample,faceSdfGeometryMask);
        mat3 headFrame=mat3(instanceFaceFrame);
        float localLightX=(transpose(headFrame)*lightDirection).x;
        faceLightingNormal=faceSdfWorldNormal(faceSdfSample,localLightX,
            headFrame,shadedNormal,faceSdfGeometryMask);
        faceIllumination=rampCoordinate;
        faceSdfWeight=0.0;
    }
    vec4 classRampRgba=dualFaceSdf?textureLod(AZ_TEX_MATCAP,vec2(rampCoordinate,.5),0.0)
        :signedMainRamp?textureLod(AZ_TEX_STYLE_MASK,vec2(rampCoordinate,.5),0.0):materialDiffuseRampRgba(rampCoordinate);
    vec3 classRamp = classRampRgba.rgb;
    vec3 indirectDiffuseNormal=shadedNormal;
    if(eyeNpr)indirectDiffuseNormal=worldHorizontalDiffuseNormal(shadedNormal);
    if(nprDiffuse) {
        float normalMode=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[0].w;
        if(normalMode>1.5) {
            if(dualFaceSdf)indirectDiffuseNormal=faceFrameRadialHorizontalDiffuseNormal(
                worldPosition,instanceFaceFrame[3].xyz,geometricNormal,
                textureLod(AZ_TEX_STYLE_MASK,textureCoordinate,0).g);
        } else if(normalMode>.5)indirectDiffuseNormal=worldHorizontalDiffuseNormal(shadedNormal);
    }
    vec3 nprAmbientResponse=nprDiffuse
        ?materialNprDiffuse(baseColor,metallic,classRampRgba,nprBaseAo,nprMainShadowVisibility,nprMainShadowVisibility,shadedNormal,viewDirection):diffuseColor;
    float characterSceneVisibility=AZURE_NPR_LIGHTING>.5
        ?mix(nprMainShadowVisibility,1.0,camera.nprGainFloor.z):shadowVisibility;
    vec3 localCharacterDiffuse=diffuseColor;
    bool localCharacterResponseReady=false;
    float projectedVisibility=1.0,projectedOcclusion=physicalAo;
    float hairViewAlpha=1.0;
    CharacterDiffuseResponse hairDiffuseResponse;
    if(projectedLighting) {
        uint encoded=uint(materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].x)>>1u;
        projectedVisibility=materialCharacterVisibility(encoded==0u?3u:encoded-1u,
            shadedNormal,characterSceneVisibility,nprMainShadowVisibility);
        projectedOcclusion*=projectedVisibility;
        hairDiffuseResponse=projectedHairDiffuseResponse(baseColor.rgb,shadedNormal,lightDirection,projectedOcclusion,
            characterSceneVisibility,hairViewAlpha);
        localCharacterDiffuse=hairDiffuseResponse.color;
        localCharacterResponseReady=true;
    }
    vec3 indirectChroma = toonIndirectChroma(classRamp, toonWeight, AZURE_MATERIAL_CLASS);
    float rampLuminance = dot(classRamp, vec3(0.2126, 0.7152, 0.0722));
    vec3 diffuseResponse = mix(vec3(diffuse), classRamp, toonWeight);
    float ambientRampVisibility = mix(
        1.0,
        mix(
            showcasePreset == 1.0 ? 0.72 : 0.72,
            0.98,
            rampLuminance),
        toonWeight);
    ambientDiffuse *= ambientRampVisibility * indirectChroma;
    float diffuseScale = strandDiffuse ? 1.0 : mix(0.62, 0.68, toonWeight);
    vec3 directDiffuse =
        diffuseColor
        * (
            diffuseResponse * diffuseScale * keyColor
                * camera.showcaseParameters.y
                * keyVisibility
            + fillDiffuse * camera.showcaseParameters.z * fillColor * indirectChroma);
    directDiffuse *= mix(1.0, 0.72, hairActive);
    uint gridX = max(uint(camera.clusterGrid.x), 1U);
    uint gridY = max(uint(camera.clusterGrid.y), 1U);
    uint gridZ = max(uint(camera.clusterGrid.z), 1U);
    vec2 screenUv = AZURE_FRAGMENT_COORD.xy / max(camera.clusterDepth.zw, vec2(1.0));
    uint clusterX = min(uint(clamp(screenUv.x, 0.0, 0.999999) * float(gridX)), gridX - 1U);
    uint clusterY = min(uint(clamp(screenUv.y, 0.0, 0.999999) * float(gridY)), gridY - 1U);
    float nearDepth = max(camera.clusterDepth.x, 0.001);
    float farDepth = max(camera.clusterDepth.y, nearDepth + 0.001);
    float viewDepth = max(
        dot(worldPosition - camera.cameraPosition.xyz, camera.cameraForward.xyz),
        nearDepth);
    float logarithmicDepth = log(viewDepth / nearDepth)
        / log(farDepth / nearDepth);
    uint clusterZ = min(
        uint(clamp(logarithmicDepth, 0.0, 0.999999) * float(gridZ)),
        gridZ - 1U);
    uint clusterIndex = (clusterZ * gridY + clusterY) * gridX + clusterX;
    vec3 clusteredDiffuse = vec3(0.0);
    vec3 sceneMainDiffuse = vec3(0.0);
    vec3 clusteredSpecular = vec3(0.0);
    vec4 sceneBands=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[17];
    bool composedSceneBands=nprDiffuse&&sceneBands.y>0.0&&AZURE_SCENE_LIGHTING>.5;
    vec3 bandMainLight=vec3(0.0),bandAdditionalLight=vec3(0.0);
#if defined(AZURE_ORDINARY_EARLY_DEPTH) && !defined(AZURE_OPAQUE_SNAPSHOT) && \
    !defined(AZURE_EXTENDED_MATERIAL_LIGHTING) && !defined(AZURE_INDEPENDENT_COVERAGE) && \
    !defined(AZURE_SURFACE_RADIANCE_REUSE) && !defined(AZURE_PROJECTED_HISTORY_LAYER) && \
    !defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_STATIC_ISOLATION)
#define AZURE_REFRACTION_ENDPOINT
    // The early blend policy admits generic glass with optional emission.
    // Use the sampled alpha, including temporal filtering, before node opacity.
    bool skipReflectedLight = AZURE_ALPHA_MODE == 2 && AZURE_MATERIAL_CLASS == 0U
        && (AZURE_MATERIAL_FEATURES & ~(0xc0000000U | 8U)) == 1024U
        && qaEffectMode == 0 && int(floor(AZURE_QA_ISOLATION + 0.5)) == 0
        && material.lamShadowColor.a == 0.0
        && sceneRefractionWeight(baseColor.a, material.hairParameters.x) == 1.0;
#endif
    vec3 sceneHairPrimary=vec3(0),sceneHairSecondary=vec3(0),sceneRim=vec3(0);
    vec3 mainHairPrimary=vec3(0),mainHairSecondary=vec3(0);
    bool mainHairAvailable=false;
    vec3 eyeHostDiffuse=vec3(0),eyeHostMatcap=vec3(0);
    vec4 eyeMatcap=vec4(0);
    float eyeViewRampAlpha=0;
    vec3 eyeDiffuseMultiplier=vec3(0);
    float eyeAlphaMultiplier=1;
    CharacterDiffuseResponse eyeDiffuseResponse;
    if(eyeRadial) {
        eyeMatcap=eyeNpr
            ? (framedEye ? projectedEyeMatcap : texture(AZ_TEX_MATCAP,eyeCoordinates.matcapUv))
            : textureLod(AZ_TEX_MATCAP,eyeCoordinates.matcapUv,0.0);
        float viewCoordinate=dot(shadedNormal,-camera.cameraForward.xyz)*.5+.5;
        eyeViewRampAlpha=textureLod(AZ_TEX_STYLE_MASK,vec2(viewCoordinate,.5),0.0).a;
        eyeDiffuseMultiplier=characterEyeDiffuseMultiplier(baseColor,eyeCoordinates.whiteMask,
            eyeProfile.highlight.rgb,eyeProfile.scattering.rgb);
        eyeAlphaMultiplier=characterEyeAlphaMultiplier(baseColor.a,eyeProfile.shape.z);
        if(eyeNpr) {
            eyeDiffuseResponse=characterEyeNprResponse(baseColor,eyeCoordinates.whiteMask,
                eyeProfile.highlight.rgb,eyeProfile.scattering.rgb,metallic,
                materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].x,
                classRampRgba,eyeViewRampAlpha,characterSceneVisibility);
            localCharacterDiffuse=eyeDiffuseResponse.color;localCharacterResponseReady=true;
        }
    }
    bool attenuateEmission=AZURE_NPR_LIGHTING>.5&&materialFeatureEnabled(16777216U)>.5
        &&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[15].w>1.5;
    bool characterLightComposition=(nprDiffuse||projectedLighting||eyeNpr)&&AZURE_NPR_LIGHTING>.5;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    uint baseReceiverBit=characterLightReceiver?2U:1U;
#else
    uint baseReceiverBit=sceneCharacter||nprDiffuse?2U:1U;
#endif
    uint receiverRange=baseReceiverBit==2U?AZURE_CLUSTER_CHARACTER_RANGE
        :(attenuateEmission?AZURE_CLUSTER_SURFACE_EMISSION_RANGE:AZURE_CLUSTER_SURFACE_RANGE);
    uvec2 lightRange=azureClusterLightRange(clusterIndex,receiverRange);
    vec4 characterBlend=vec4(0,0,0,1);
    uint sceneLightCount = uint(max(camera.clusterGrid.w, 0.0));
#if defined(AZURE_REFRACTION_ENDPOINT)
    // Full transmission may skip reflections only when no environment is retained.
    // Keep implicit derivatives outside this per-fragment branch.
    if (azureFixedMaterialFeatureValue == 1024U && skipReflectedLight && !sceneCharacter && !nprDiffuse && !eyeRadial
        && !dualFaceSdf && !projectedLighting && !attenuateEmission && !characterLightComposition) {
        if (any(notEqual(diffuseColor,vec3(0)))) {
            for (uint slot=0U; slot<lightRange.y; ++slot) {
                uint id=clusterIndexData.indices[lightRange.x+slot];
                if (id>=sceneLightCount) continue;
                ClusterLight light=sceneLightData.lights[id];
                if ((uint(light.boxParameters.w)&baseReceiverBit)==0U) continue;
                float response=light.characterResponse.x;
                if (response==2.0 || response==3.0 || response==4.0 || response==5.0 || response==6.0) continue;
                SceneLightSample incident=sampleSceneLight(light,worldPosition,false);
                if (incident.attenuation==0.0) continue;
                float cosine=max(dot(shadedNormal,incident.direction),0.0);
                vec3 radiance=light.colorIntensity.rgb*light.colorIntensity.w*incident.attenuation;
                if (light.coneType.y>1.5 && light.directionOuter.w>.5) radiance*=shadowVisibility;
                vec3 contribution=diffuseColor*radiance*vec3(cosine)*diffuseScale;
                clusteredDiffuse+=contribution;
                if (float(id)==camera.nprLightingParameters.y) sceneMainDiffuse=contribution;
            }
        }
    } else
#endif

    for (uint lightOffset = 0U; lightOffset < lightRange.y; ++lightOffset) {
        uint lightIndex = clusterIndexData.indices[lightRange.x + lightOffset];
        if (lightIndex >= sceneLightCount) {
            continue;
        }
        ClusterLight light = sceneLightData.lights[lightIndex];
        uint receiverBit=baseReceiverBit;
        bool colorBlend=light.characterResponse.x==2.0||light.characterResponse.x==3.0;
        if(colorBlend&&attenuateEmission)receiverBit=2U;
        if((uint(light.boxParameters.w)&receiverBit)==0U)continue;
        bool materialRim=light.characterResponse.x==6.0;
        bool screenRim=light.characterResponse.x==4.0||materialRim,specularOnly=light.characterResponse.x==5.0;
        if(colorBlend) {
            if(characterLightComposition||attenuateEmission) {
                SceneLightSample blendSample=sampleSceneLight(light,worldPosition,light.characterResponse.x==3.0);
                if(blendSample.attenuation>.0001) {
                    float weight=characterColorBlendWeight(blendSample.attenuation,dot(geometricNormal,blendSample.direction),light.characterResponse.yz);
                    if(!attenuateEmission)characterBlend.rgb=mix(characterBlend.rgb,light.colorIntensity.rgb*light.colorIntensity.w,weight);
                    characterBlend.a*=1.0-weight;
                }
            }
            continue;
        }
        bool transparentHairHighlights=AZURE_ALPHA_MODE==2&&projectedLighting
            &&(projectedHairFlags&3U)==2U;
        bool transparentNprHighlights=nprDiffuse&&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[3].w>.5;
        if((screenRim||specularOnly)&&(!characterLightComposition||(AZURE_ALPHA_MODE==2&&!transparentHairHighlights&&!transparentNprHighlights)))continue;
        SceneLightSample sampled=sampleSceneLight(light,worldPosition,false);
        // Exact zero incident energy has no ordinary-surface BRDF contribution.
        // Character composition keeps its material-frame and main-light state.
        if(!sceneCharacter&&!characterLightComposition&&sampled.attenuation==0.0)continue;
        vec3 toLight=sampled.incoming,pointDirection=sampled.direction;
        float distanceSquared=sampled.distanceSquared,attenuation=sampled.attenuation;
        vec3 localLightingNormal=dualFaceSdf && light.coneType.y<=1.5
            ? faceLightingNormal : shadedNormal;
        float pointDiffuse = max(dot(localLightingNormal, pointDirection), 0.0);
        vec3 radiance = light.colorIntensity.rgb
            * light.colorIntensity.w * attenuation;
        if(composedSceneBands&&!screenRim&&!specularOnly) {
            if(float(lightIndex)==camera.nprLightingParameters.y)bandMainLight+=radiance;
            else bandAdditionalLight+=radiance;
        }
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        if(objectMainShadow&&float(lightIndex)==camera.nprLightingParameters.y)radiance*=shadowVisibility;
        else if(light.coneType.y>1.5&&light.directionOuter.w>.5&&!objectMainShadow)radiance*=shadowVisibility;
#else
        if(light.coneType.y>1.5&&light.directionOuter.w>.5)radiance*=shadowVisibility;
#endif
        if(screenRim) {
            bool facingRim=materialRim&&(transparentHairHighlights||(nprDiffuse
                &&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[1].x>.5));
            vec3 radial=worldPosition-instanceFaceFrame[3].xyz;radial.y=1.0/16384.0;radial=normalize(radial);
            if(facingRim) {
                if(!(qaEffectMode==4&&qaEffectDisabled)&&attenuation>.0001) {
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
                    if(nprDiffuse&&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[1].x>1.5)
                        sceneRim+=radiance*characterFaceMaskedRimResponse(materialNprLitAlbedo(baseColor.rgb,shadedNormal,viewDirection),
                            light.characterResponse.z,light.characterResponse.y,faceLightingNormal,viewDirection,
                            pointDirection,camera.cameraForward.xyz,radial,instanceFaceFrame[0].xyz,instanceFaceFrame[2].xyz,
                            textureLod(AZ_TEX_STYLE_MASK,textureCoordinate,0.0).a);
                    else
#endif
                    sceneRim+=radiance*characterFacingRimResponse(transparentHairHighlights?baseColor.rgb:
                        materialNprLitAlbedo(baseColor.rgb,shadedNormal,viewDirection)
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
                        *(viewRampLayer ? 1.0-metallic : 1.0)
#endif
                        ,
                        light.characterResponse.z,light.characterResponse.y,shadedNormal,viewDirection,
                        pointDirection,camera.cameraForward.xyz,radial);
                }
            } else {
#if !defined(AZURE_OPAQUE_SNAPSHOT)
            if(!(qaEffectMode==4&&qaEffectDisabled)&&attenuation>.0001) {
                vec2 screenNormal=vec2(dot(shadedNormal,camera.cameraRight.xyz),-dot(shadedNormal,camera.cameraUp.xyz));
                float normalSquared=dot(screenNormal,screenNormal);
                screenNormal=normalSquared>1e-12?screenNormal*inversesqrt(normalSquared):vec2(0);
                vec2 extent=vec2(textureSize(overlaySceneDepth,0));
                vec2 offset=screenNormal*vec2(extent.y/extent.x,1.0)*(.006*light.characterResponse.y);
                vec2 halfPixel=.5/extent;
                vec2 depthUv=clamp(AZURE_FRAGMENT_COORD.xy/extent+offset,halfPixel,1.0-halfPixel);
                float sceneDepth=textureLod(overlaySceneDepth,depthUv,0.0).r;
                float surfaceDepth=dot(worldPosition-camera.cameraPosition.xyz,camera.cameraForward.xyz);
                sceneRim+=radiance*characterScreenRimResponse(baseColor.rgb,light.characterResponse.z,shadedNormal,
                    pointDirection,camera.cameraForward.xyz,radial,sceneDepth,surfaceDepth);
            }
#elif !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
            if (attenuation > .0001 && light.colorIntensity.w > 0.0 && (uint(light.boxParameters.w) & 2u) != 0u)
                deferScreenRim = true;
#endif
            }
            continue;
        }
        bool characterLight=light.characterResponse.x==1.0&&(sceneCharacter||nprDiffuse);
        if(characterLight&&light.characterResponse.w>0.0) {
            LineLightGeometry line=lineLightGeometry(toLight,light.directionOuter.xyz,light.characterResponse.w);
            radiance*=line.factor*(light.coneType.z<1.5?distanceSquared+1.0:1.0);
            pointDirection=line.direction;pointDiffuse=max(dot(localLightingNormal,pointDirection),0.0);
        }
        vec2 localResponse=light.characterResponse.yz;
        if(nprDiffuse)localResponse.x*=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[3].y;
        vec3 wrapNormal=localLightingNormal;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        if(dualFaceSdf&&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].w>.5)
            wrapNormal=indirectDiffuseNormal;
#endif
        vec3 characterRadiance=characterLight?characterLocalLightRadiance(radiance,
            dot(wrapNormal,pointDirection),localResponse,characterSceneVisibility):radiance;
        if(!specularOnly) {
        if (eyeRadial && !eyeNpr && AZURE_VIEW_SCENE_LIGHTING) {
            // This host adapter is independent from the unbound native NPR globals.
            vec4 ramp=textureLod(AZ_TEX_STYLE_MASK,vec2(dot(shadedNormal,pointDirection)*.5+.5,.5),0.0);
            vec3 illumination=radiance*pointDiffuse;
            eyeHostDiffuse+=baseColor.rgb*eyeDiffuseMultiplier*ramp.rgb*illumination*eyeAlphaMultiplier;
            float selection=light.coneType.y>1.5&&light.directionOuter.w>.5?1.0-shadowVisibility:0.0;
            eyeHostMatcap+=characterEyeMatcap(eyeMatcap,eyeProfile.matcap,eyeViewRampAlpha,ramp.a,
                selection,eyeProfile.shape.w,illumination);
        }
        vec3 localDiffuseResponse=vec3(pointDiffuse);
        if(dualFaceSdf) {
            vec4 localDistanceSample;
            float localCoordinate=dualFaceRampCoordinate(pointDirection,localLightingNormal,localDistanceSample,faceSdfGeometryMask);
            localDiffuseResponse=textureLod(AZ_TEX_MATCAP,vec2(localCoordinate,.5),0.0).rgb;
        } else if(sceneCharacter) {
            float coordinate=materialFeatureEnabled(8192U)>.5
                ? dot(shadedNormal,pointDirection)*.5+.5 : pointDiffuse;
            localDiffuseResponse=mix(vec3(pointDiffuse),materialDiffuseRamp(coordinate),toonWeight);
        }
        if(characterLight) {
            if(!localCharacterResponseReady) {
                if(nprDiffuse)localCharacterDiffuse=materialNprDiffuse(baseColor,metallic,classRampRgba,nprBaseAo,
                    characterSceneVisibility,nprMainShadowVisibility,shadedNormal,viewDirection);
                localCharacterResponseReady=true;
            }
            clusteredDiffuse+=localCharacterDiffuse*characterRadiance;
        } else if(eyeNpr) {
            bool composedMain=float(lightIndex)==camera.nprLightingParameters.y;
            if(!composedMain) {
                vec4 ramp=textureLod(AZ_TEX_STYLE_MASK,vec2(dot(shadedNormal,pointDirection)*.5+.5,.5),0);
                CharacterDiffuseResponse response=characterEyeNprResponse(baseColor,eyeCoordinates.whiteMask,
                    eyeProfile.highlight.rgb,eyeProfile.scattering.rgb,metallic,
                    materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[6].x,
                    ramp,eyeViewRampAlpha,light.coneType.y>1.5&&light.directionOuter.w>.5?shadowVisibility:1.0);
                clusteredDiffuse+=response.color*radiance*(light.coneType.y>1.5?1.0:pointDiffuse);
            }
        } else if(nprDiffuse) {
            float localCoordinate=dot(shadedNormal,pointDirection)*.5+.5;
            vec4 localRamp;
            if(dualFaceSdf) {
                vec4 distanceValue;
                localCoordinate=dualFaceRampCoordinate(pointDirection,localLightingNormal,distanceValue,faceSdfGeometryMask);
                localRamp=textureLod(AZ_TEX_MATCAP,vec2(localCoordinate,.5),0);
            } else localRamp=materialDiffuseRampRgba(localCoordinate);
            float visibility=light.coneType.y>1.5&&light.directionOuter.w>.5?shadowVisibility:1.0;
            // Source local-light modes are separate from its main-light
            // composition. This explicit host adapter retains cosine-weighted
            // local irradiance and the main-direction color response.
            vec3 response=light.coneType.y>1.5
                ?materialNprDiffuse(baseColor,metallic,localRamp,nprBaseAo,visibility,nprMainShadowVisibility,shadedNormal,viewDirection)
                :nprAmbientResponse*pointDiffuse;
            // Color selection and incident-energy visibility are independent.
            // The native illumination expression gates its main-light term
            // with scene visibility even when color selects an indoor tint.
            bool composedMain=AZURE_NPR_LIGHTING>.5&&float(lightIndex)==camera.nprLightingParameters.y;
            if(!composedMain)clusteredDiffuse+=response*radiance;
        } else {
            vec3 contribution=diffuseColor* radiance*localDiffuseResponse*diffuseScale;
            clusteredDiffuse+=contribution;
            if(float(lightIndex)==camera.nprLightingParameters.y)sceneMainDiffuse=contribution;
        }
        }
#if defined(AZURE_REFRACTION_ENDPOINT)
        if (!skipReflectedLight)
#endif
        {
            vec3 pointHalfDirection = characterDirectHalf(pointDirection, viewDirection);
            float pointSpecular = pow(
                max(dot(shadedNormal, pointHalfDirection), 0.0), specularPower);
            vec3 pointResponse = microfacetSurface
                ? directSurfaceSpecular(f0, roughness, pointDiffuse, normalDotView,
                    max(dot(shadedNormal, pointHalfDirection), 0.0), max(dot(viewDirection, pointHalfDirection), 0.0))
                : f0 * pointSpecular * pointDiffuse * mix(0.7, 0.12, roughness);
            bool composedRamp=specularRamp&&AZURE_NPR_LIGHTING>.5
                &&float(lightIndex)==camera.nprLightingParameters.y;
            if(!composedRamp)clusteredSpecular += pointResponse * radiance * light.boxParameters.z;
        }
        if(sceneCharacter && hairActive>0.0 && !(qaEffectMode==3 && qaEffectDisabled)) {
            vec3 hairRadiance=(characterLight||specularOnly)?characterRadiance*pointDiffuse*light.boxParameters.z:radiance;
            if(projectedHair) {
                bool composedHair=projectedLighting&&float(lightIndex)==camera.nprLightingParameters.y;
                bool integrateIncident=azureHairPixelIntegral&&(AZURE_MATERIAL_FEATURES&8388608U)!=0U&&!composedHair&&(characterLight||specularOnly);
                CharacterProjectedHairEnergy energy;
                if(integrateIncident){
                    vec2 unusedLine;ProjectedHairIncident incident=ProjectedHairIncident(radiance,
                        vec4(characterLight?2.0:1.0,localResponse,characterSceneVisibility),vec4(0),light.boxParameters.z,1,1);
                    energy=projectedHairResponseWeighted(viewDirection,pointDirection,light.coneType.y>1.5,false,incident,unusedLine);
                    hairRadiance=vec3(1);
                }else energy=projectedHairDirect(viewDirection,pointDirection,light.coneType.y>1.5);
                if(projectedLighting&&float(lightIndex)==camera.nprLightingParameters.y) {
                    mainHairAvailable=true;
                    mainHairPrimary=energy.primary;mainHairSecondary=energy.secondary;
                } else {
                    sceneHairPrimary+=energy.primary*hairRadiance*material.featureParameters.y;
                    // The observed local-light variant only contributes its main lobe.
                    if(light.coneType.y>1.5)sceneHairSecondary+=energy.secondary*hairRadiance*material.featureParameters.y;
                }
            } else {
            vec3 highlightNormal=normalize(tangentToWorld*decodePackedHairNormal(hairData.ba));
            CharacterHairHighlight highlight=characterHairLobes(shadedNormal,tangent,bitangent,highlightNormal,
                viewDirection,pointDirection,tangentToWorld*material.matcapColor.xyz,
                material.hairParameters.x,material.hairParameters.w);
            vec2 bands=highlight.bands;
            float visibility=smoothstep(-.20,.45,dot(geometricNormal,viewDirection));
            vec2 rampExtent=vec2(textureSize(AZ_TEX_TOON_RAMP,0));
            float hairRamp=dot(textureLod(AZ_TEX_TOON_RAMP,vec2(
                clamp(highlight.ramp,.5/rampExtent.x,1-.5/rampExtent.x),
                (material.hairParameters.z+.5)/rampExtent.y),0).rgb,vec3(.2126,.7152,.0722));
            if(materialFeatureEnabled(512U)>.5) {
                float width=float(textureSize(AZ_TEX_MATCAP,0).x);
                hairRamp=textureLod(AZ_TEX_MATCAP,vec2((highlight.ramp*(width-1)+.5)/width,.5),0).r;
            }
            vec3 energy=((characterLight||specularOnly)?characterRadiance*light.boxParameters.z:radiance)*pointDiffuse*material.hairParameters.y
                *material.featureParameters.y*hairRamp;
            sceneHairPrimary+=mix(baseColor.rgb,vec3(1,.68,.74),.18)
                *bands.x*mix(.58,1.0,visibility)*.58*energy;
            sceneHairSecondary+=mix(baseColor.rgb,vec3(.72,.88,1),.12)
                *bands.y*mix(.35,.72,visibility)*.22*energy;
            }
        }
        if(sceneCharacter && !specularOnly && !(qaEffectMode==4 && qaEffectDisabled)) {
            sceneRim+=radiance*characterRimFalloff(normalDotView)
                *smoothstep(-.25,.65,dot(shadedNormal,pointDirection))
                *material.styleParameters.w*.12;
        }
    }
    directDiffuse += clusteredDiffuse * mix(1.0, 0.72, hairActive);
    float shadowRegion = 1.0 - smoothstep(0.38, 0.66, rampLuminance);
    float shadowSystemWeight = clamp(
        bandEnabled * material.styleParameters.x,
        0.0,
        1.0);
    float shadowWeight =
        max(shadowRegion, (1.0 - shadowVisibility) * 0.72)
        * shadowSystemWeight * material.styleParameters.y
        * materialFeatureEnabled(1U);
    shadowWeight *= AZURE_MATERIAL_CLASS == 2U
        ? 0.28
        : (AZURE_MATERIAL_CLASS == 1U ? 0.62 : 1.0);
    vec3 lamShadowTint = mix(
        vec3(1.0),
        material.lamShadowColor.rgb,
        material.lamShadowColor.a * shadowWeight
            * (showcasePreset == 1.0 ? 0.36 : 0.36));
    float aoClassWeight = AZURE_MATERIAL_CLASS == 2U
        ? 0.10
        : (AZURE_MATERIAL_CLASS == 1U ? 0.28 : 1.0);
    vec3 aoShadowTint = mix(
        vec3(1.0),
        material.aoColor.rgb,
        material.aoColor.a
            * (0.10 + clamp(shadowWeight + styleMask * 0.42, 0.0, 1.0)
                * 0.38)
            * aoClassWeight);
    // Hair AO is a stable stylized volume layer, not merely a multiplier in
    // already shadowed pixels. Several source instances author AO alpha as
    // zero, so Hair uses the authored RGB with a conservative class fallback.
    vec3 hairAoColor = material.aoColor.a > 0.01
        ? material.aoColor.rgb
        : vec3(0.255);
    vec3 hairAoTint=mix(vec3(1),hairAoColor,hairActive*(1.0-physicalAo)*.65);
    aoShadowTint*=hairAoTint;
    vec3 tintedDiffuse=ambientDiffuse*aoShadowTint*physicalAo + directDiffuse*lamShadowTint;
    // Toon/environment energy may raise the hair value but must not erase its
    // authored red hue. Reproject only the diffuse hair layer onto the base
    // hue; specular and KK remain independent highlights.
    float hairDiffusePeak = max(
        max(tintedDiffuse.r, tintedDiffuse.g),
        tintedDiffuse.b);
    float hairDiffuseFloor = hairBasePeak * mix(0.24, 0.42, rampLuminance);
    hairDiffusePeak = max(hairDiffusePeak, hairDiffuseFloor);
    vec3 huePreservedHair = hairBaseHue * hairDiffusePeak;
    tintedDiffuse = mix(
        tintedDiffuse,
        huePreservedHair,
        hairActive * 0.80);
    float faceActive = AZURE_MATERIAL_CLASS == 2U && !dualFaceSdf ? 1.0 : 0.0;
    tintedDiffuse *= mix(vec3(1.0), vec3(0.86, 0.77, 0.74), faceActive);
    tintedDiffuse *= mix(
        vec3(1.0),
        camera.faceSdfShadowColor.rgb,
        (1.0 - faceIllumination)
            * faceSdfWeight
            * camera.faceSdfShadowColor.a
            * 0.55);
    vec3 directSpecular =
        (microfacetSurface
            ? directSurfaceSpecular(f0, roughness, diffuse, normalDotView,
                max(dot(shadedNormal, halfDirection), 0.0), max(dot(viewDirection, halfDirection), 0.0))
                * keyColor * camera.showcaseParameters.y
            : f0 * specularLobe * diffuse * mix(0.7, 0.12, roughness))
        * keyVisibility * material.styleParameters.z;
    directSpecular += clusteredSpecular * material.styleParameters.z;
    ambientSpecular *= material.styleParameters.z;
    float dielectricSpecularWeight = AZURE_MATERIAL_CLASS == 1U
        ? 0.05
        : (AZURE_MATERIAL_CLASS == 2U
            ? 0.03
            : (AZURE_MATERIAL_CLASS == 3U ? 0.08 : 1.0));
    ambientSpecular *= dielectricSpecularWeight;
    directSpecular *= dielectricSpecularWeight;
    // Prevent a bright sky texel from bleaching red hair to grey. Hair uses
    // its base hue as the energy-preserving environment response.
    ambientSpecular = mix(
        ambientSpecular,
        ambientSpecular * mix(baseColor.rgb, vec3(1.0), 0.18),
        hairActive);
    directSpecular *= mix(1.0, 1.30, styleMask * toonWeight)
        * mix(1.0, 0.72, hairActive);
    ambientSpecular *= mix(1.0, 1.12, styleMask * toonWeight)
        * mix(1.0, 0.68, hairActive);
    if (qaEffectMode == 5 && qaEffectDisabled) {
        ambientSpecular = vec3(0.0);
        directSpecular = vec3(0.0);
    }
    float rimNormalDotView=dualFaceSdf
        ? abs(dot(faceLightingNormal,viewDirection)) : normalDotView;
    float rim = characterRimFalloff(rimNormalDotView)
        * smoothstep(-0.25, 0.65, dot(faceLightingNormal, -fillDirection));
    vec3 rimLighting =
        mix(rimColor, baseColor.rgb, 0.22)
        * rim
        * camera.showcaseParameters.w
        * bandEnabled
        * material.styleParameters.w
        * (1.0 - platformMask);
    rimLighting *= mix(1.0, 0.22, hairActive);
    rimLighting = mix(
        rimLighting,
        rimLighting * hairBaseHue,
        hairActive * 0.75);
    if (qaEffectMode == 4 && qaEffectDisabled) {
        rimLighting = vec3(0.0);
    }
    vec3 kkSpecular=vec3(0),secondaryKkSpecular=vec3(0);
    if(hairActive>0.0&&!projectedHair) {
    vec3 hairHighlightNormal = normalize(
        tangentToWorld * decodePackedHairNormal(hairData.ba));
    CharacterHairHighlight highlight=characterHairLobes(shadedNormal,tangent,bitangent,hairHighlightNormal,
        viewDirection,lightDirection,tangentToWorld*material.matcapColor.xyz,
        material.hairParameters.x,material.hairParameters.w);
    float kkLobe=highlight.ramp;
    float kkBand=highlight.bands.x;
    float secondaryKkBand=highlight.bands.y;
    float hairViewVisibility = smoothstep(
        -0.20,
        0.45,
        dot(geometricNormal, viewDirection));
    vec3 kkTint = mix(
        baseColor.rgb,
        vec3(1.0, 0.68, 0.74),
        0.18);
    kkSpecular =
        kkTint
        * kkBand
        * mix(0.58, 1.0, hairViewVisibility)
        * material.hairParameters.y
        * 0.58
        * hairActive
        * material.featureParameters.y
        * bandEnabled;
    vec3 secondaryKkTint = mix(
        baseColor.rgb,
        vec3(0.72, 0.88, 1.0),
        0.12);
    secondaryKkSpecular =
        secondaryKkTint
        * secondaryKkBand
        * mix(0.35, 0.72, hairViewVisibility)
        * material.hairParameters.y
        * 0.22
        * hairActive
        * material.featureParameters.y
        * bandEnabled;
    vec2 rampSize=vec2(textureSize(AZ_TEX_TOON_RAMP,0));
    float kkRamp=dot(textureLod(AZ_TEX_TOON_RAMP,vec2(clamp(kkLobe,.5/rampSize.x,1-.5/rampSize.x),(material.hairParameters.z+.5)/rampSize.y),0).rgb,vec3(.2126,.7152,.0722));
    if (materialFeatureEnabled(512U)>0.5) {
        float rampWidth=float(textureSize(AZ_TEX_MATCAP,0).x);
        kkRamp=textureLod(AZ_TEX_MATCAP,vec2((clamp(kkLobe,0,1)*(rampWidth-1)+.5)/rampWidth,.5),0).r;
    }
    kkSpecular*=kkRamp;
    secondaryKkSpecular*=kkRamp;
    kkSpecular=min(kkSpecular,vec3(material.matcapColor.w));
    }
    if(projectedHair) {
        CharacterProjectedHairEnergy energy=projectedHairDirect(viewDirection,lightDirection,true);
        vec3 lightEnergy=keyColor*camera.showcaseParameters.y*keyVisibility
            *material.featureParameters.y*bandEnabled;
        kkSpecular=min(energy.primary*lightEnergy,vec3(material.matcapColor.w));
        secondaryKkSpecular=energy.secondary*lightEnergy;
    }
    if (qaEffectMode == 3 && qaEffectDisabled) {
        kkSpecular = vec3(0.0);
        secondaryKkSpecular = vec3(0.0);
    }
    float outputAlpha = AZURE_ALPHA_MODE == 2 ? baseColor.a : 1.0;
#if !defined(AZURE_OPAQUE_SNAPSHOT)
    if (browOverlay) {
        // M_Common_Brow uses a constant Opaccity parameter; the face texture
        // alpha is not the brow mask and is intentionally ignored here.
        float sceneDepth=texture(overlaySceneDepth,AZURE_FRAGMENT_COORD.xy/camera.clusterDepth.zw).r;
        float overlayDepth=dot(worldPosition-camera.cameraPosition.xyz,camera.cameraForward.xyz);
        float fade=clamp((sceneDepth-overlayDepth)/max(material.featureParameters.z,.0001),0.0,1.0);
        outputAlpha = material.featureParameters.y * fade;
    }
#endif
    vec3 emissive =
        specularEmissive.rgb * material.emissiveStrength * 6.0
        * material.featureParameters.z
        * materialFeatureEnabled(8U);
    if (qaEffectMode == 6 && qaEffectDisabled) {
        emissive = vec3(0.0);
    }
    vec3 matcapAccent=vec3(0);
    if(materialFeatureEnabled(4U)>0.5&&material.matcapColor.a!=0.0) {
    vec3 cameraForward = normalize(worldPosition - camera.cameraPosition.xyz);
    vec3 cameraRight = normalize(cross(cameraForward, vec3(0.0, 1.0, 0.0)));
    vec3 cameraUp = normalize(cross(cameraRight, cameraForward));
    vec2 matcapUv = clamp(
        vec2(
            dot(shadedNormal, cameraRight) * 0.5 + 0.5,
            0.5 - dot(shadedNormal, cameraUp) * 0.5),
        vec2(0.002),
        vec2(0.998));
    vec2 matcapTexel = 5.0 / vec2(textureSize(AZ_TEX_MATCAP, 0));
    float matcapMask =
        texture(AZ_TEX_MATCAP, matcapUv).r * 0.20
        + texture(AZ_TEX_MATCAP, matcapUv + vec2(matcapTexel.x, 0.0)).r * 0.125
        + texture(AZ_TEX_MATCAP, matcapUv - vec2(matcapTexel.x, 0.0)).r * 0.125
        + texture(AZ_TEX_MATCAP, matcapUv + vec2(0.0, matcapTexel.y)).r * 0.125
        + texture(AZ_TEX_MATCAP, matcapUv - vec2(0.0, matcapTexel.y)).r * 0.125
        + texture(AZ_TEX_MATCAP, matcapUv + matcapTexel).r * 0.075
        + texture(AZ_TEX_MATCAP, matcapUv - matcapTexel).r * 0.075
        + texture(AZ_TEX_MATCAP,
            matcapUv + vec2(matcapTexel.x, -matcapTexel.y)).r * 0.075
        + texture(AZ_TEX_MATCAP,
            matcapUv + vec2(-matcapTexel.x, matcapTexel.y)).r * 0.075;
    vec3 matcapTint = mix(
        baseColor.rgb,
        material.matcapColor.rgb,
        0.10);
    matcapAccent =
        matcapMask
        * matcapTint
        * material.matcapColor.a
        * material.featureParameters.w
        * materialFeatureEnabled(4U)
        * bandEnabled
        * 0.055;
    }
    vec3 beautyColor;
    AZURE_VIEW_SUM(beautyColor, tintedDiffuse, ambientSpecular, directSpecular, rimLighting,
        kkSpecular, secondaryKkSpecular, matcapAccent, emissive);
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_OPAQUE_SNAPSHOT)
    int qaIsolationMode = azureOrdinaryOpaque ? 0 : int(floor(AZURE_QA_ISOLATION + 0.5));
#else
    int qaIsolationMode = int(floor(AZURE_QA_ISOLATION + 0.5));
#endif
#if defined(AZURE_OPAQUE_SNAPSHOT)
    if (AZURE_VIEW_SSR_ACTIVE) qaIsolationMode = 0;
#endif
    // Keep incident diffuse light separate from albedo, AO and material response.
    vec3 qaIrradiance = vec3(0);
    vec3 sceneReflectionRadiance=vec3(0);
    vec3 sceneReflectionResponse=environmentResponse;
#if defined(AZURE_PROBE_FIELD)
#if defined(AZURE_REUSE_PROBE_DIFFUSE_TEXEL)
    float probeDiffuseMip=float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1);
    vec3 probeDiffuseTexel=textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(indirectDiffuseNormal),probeDiffuseMip).rgb;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    float diffuseIntensity=globalDiffuseEnvironment?globalEnvironmentIntensity:camera.clusterLighting.y;
#else
    float diffuseIntensity=camera.clusterLighting.y;
#endif
    vec3 reflectionDiffuseIncident=probeDiffuseTexel*diffuseIntensity;
#else
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    vec3 reflectionDiffuseIncident=textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(indirectDiffuseNormal),float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1)).rgb*(globalDiffuseEnvironment?globalEnvironmentIntensity:camera.clusterLighting.y);
#else
    vec3 reflectionDiffuseIncident=textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(indirectDiffuseNormal),float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1)).rgb*camera.clusterLighting.y;
#endif
#endif
#endif
    bool overlayDisabled = qaEffectMode == 9 && qaEffectDisabled;
    float overlayVisible = overlayMaterial && !overlayDisabled ? 1.0 : 0.0;
    beautyColor = mix(beautyColor, baseColor.rgb, overlayVisible);
    if (overlayMaterial && overlayDisabled) {
        outputAlpha = 0.0;
    }
    if (AZURE_VIEW_SCENE_LIGHTING) {
        // Scene mode consumes only declared light/environment contributions.
        // Specialized native character passes are selected separately.
        float angle = camera.clusterLighting.z;
        vec3 envNormal = indirectDiffuseNormal;
        vec3 envReflection = reflectionDirection;
        envNormal.xz = mat2(cos(angle),sin(angle),-sin(angle),cos(angle))*envNormal.xz;
        envReflection.xz = mat2(cos(angle),sin(angle),-sin(angle),cos(angle))*envReflection.xz;
#if defined(AZURE_REUSE_PROBE_DIFFUSE_TEXEL)
        float lastMip=probeDiffuseMip;
        vec3 diffuseTexel;
        if(canReuseDiffuseEnvironmentTexel(angle,indirectDiffuseNormal.xz,envNormal.xz))
            diffuseTexel=probeDiffuseTexel;
        else
            diffuseTexel=textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(envNormal),lastMip).rgb;
#else
        float lastMip = float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1);
        vec3 diffuseTexel = textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(envNormal),lastMip).rgb;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        float diffuseIntensity = globalDiffuseEnvironment ? globalEnvironmentIntensity : camera.clusterLighting.y;
#else
        float diffuseIntensity = camera.clusterLighting.y;
#endif
#endif
        ambientDiffuse=(nprDiffuse?nprAmbientResponse:diffuseColor*physicalAo)*diffuseTexel*diffuseIntensity;
        if (qaIsolationMode == 25) qaIrradiance = diffuseTexel * diffuseIntensity;
#if defined(AZURE_REFRACTION_ENDPOINT)
        if (!skipReflectedLight)
#endif
        sceneReflectionRadiance=textureLod(AZ_TEX_ENVIRONMENT,
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
            directionToEquirectangular(envReflection),roughness*lastMip).rgb*(globalReflectionEnvironment?globalEnvironmentIntensity:camera.clusterLighting.y);
#else
            directionToEquirectangular(envReflection),roughness*lastMip).rgb*camera.clusterLighting.y;
#endif
        if(sceneCharacter)sceneReflectionResponse*=material.styleParameters.z*dielectricSpecularWeight;
        if(qaEffectMode==5&&qaEffectDisabled)sceneReflectionResponse=vec3(0);
        ambientSpecular=sceneReflectionResponse*sceneReflectionRadiance;
        directDiffuse = clusteredDiffuse;
        directSpecular = clusteredSpecular;
        if(qaEffectMode==5&&qaEffectDisabled)directSpecular=vec3(0);
        emissive = specularEmissive.rgb * material.emissiveStrength * materialFeatureEnabled(8U);
        rimLighting=vec3(0);kkSpecular=vec3(0);secondaryKkSpecular=vec3(0);
        if(sceneCharacter) {
            if(!nprDiffuse)ambientDiffuse*=indirectChroma;
            // Character response is applied to the shared incident radiance.
            directSpecular*=material.styleParameters.z*dielectricSpecularWeight;
            if(qaEffectMode==5 && qaEffectDisabled){ambientSpecular=vec3(0);directSpecular=vec3(0);}
            kkSpecular=min(sceneHairPrimary,vec3(material.matcapColor.w));
            secondaryKkSpecular=sceneHairSecondary;
            rimLighting=sceneRim;
        }
        if(!sceneCharacter&&nprDiffuse)rimLighting=sceneRim;
        AZURE_VIEW_SUM(beautyColor, directDiffuse, directSpecular, ambientDiffuse, ambientSpecular,
            emissive, kkSpecular, secondaryKkSpecular, rimLighting);
        if(overlayMaterial)beautyColor=overlayVisible>.5?baseColor.rgb:vec3(0);
    }
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    if(camera.irradianceDimensionsEnabled.w>.5&&!globalDiffuseEnvironment){
#else
    if(camera.irradianceDimensionsEnabled.w>.5){
#endif
        vec4 volume=evaluateIrradianceVolume(worldPosition,indirectDiffuseNormal,!(nprDiffuse||projectedLighting||eyeNpr));
#if defined(AZURE_PROBE_FIELD)
        reflectionDiffuseIncident=mix(reflectionDiffuseIncident,volume.rgb,volume.w);
#endif
        vec3 blended=ambientDiffuse*(1-volume.w)+(nprDiffuse?nprAmbientResponse:diffuseColor*physicalAo)*volume.rgb;
        // Grid samples are already weighted. Only uncovered energy uses the sky.
        if (qaIsolationMode == 25) qaIrradiance = qaIrradiance * (1.0 - volume.w) + volume.rgb;
        AZURE_VIEW_REPLACE(beautyColor, ambientDiffuse, blended);
    }
    if(composedSceneBands) {
        // The scene probe provides the bright and dark hemispheres.
        // Match the source's shortened SH axis before the single material band.
        vec3 axis=sceneShadowDirection*(2.0/3.0);
        vec4 bright=evaluateIrradianceVolume(worldPosition,axis,false);
        vec4 dark=evaluateIrradianceVolume(worldPosition,-axis,false);
        if(bright.w<1.0) {
            float endMip=float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1);
            vec3 fallback=textureLod(AZ_TEX_ENVIRONMENT,
                directionToEquirectangular(sceneShadowDirection),endMip).rgb*camera.clusterLighting.y;
            bright.rgb+=fallback*(1.0-bright.w);
            dark.rgb+=fallback*(1.0-dark.w);
        }
        vec3 incident=bandMainLight+bright.rgb+bandAdditionalLight*sceneBands.w;
        incident=mix(clamp(incident,sceneBands.x,sceneBands.y),vec3(1.0),sceneBands.z);
        vec3 direct=baseColor.rgb*incident;
        vec3 shadow=sampleShadowColorLut(AZ_TEX_SHADOW_COLOR_LUT,baseColor.rgb)*incident;
        shadow=min(direct,mix(shadow,baseColor.rgb,clamp(dark.rgb,0.0,sceneBands.y)));
        // The main light owns the cascade. Additional light energy enters the
        // illumination before band selection and never samples another shadow.
        float coordinate=clamp(dot(shadedNormal,sceneShadowDirection)*.5+.5,0.0,1.0);
        float visibility=materialDiffuseRampRgba(coordinate*shadowVisibility).a;
        vec3 diffuse=mix(shadow,direct,visibility);
        float specularWeight=clamp(material.styleParameters.z,0.0,1.0);
        beautyColor+=diffuse-directDiffuse-ambientDiffuse
            +(specularWeight-1.0)*(ambientSpecular+directSpecular);
        directDiffuse=diffuse;
        ambientDiffuse=vec3(0.0);
        directSpecular*=specularWeight;
        ambientSpecular*=specularWeight;
        sceneReflectionResponse*=specularWeight;
    } else if((nprDiffuse||projectedLighting||eyeNpr)&&AZURE_NPR_LIGHTING>.5){
        float visibility=mix(nprMainShadowVisibility,1.0,camera.nprGainFloor.z);
        CharacterDiffuseResponse response;
        vec3 incident=camera.nprAmbientColor.rgb;
        vec4 mainRadiance=camera.nprMainRadiance;
        float hairShadowScale=1.0;
        if(eyeNpr) {
            PackedMaterialSurfaceProfile profile=materialSurfaceProfiles.profiles[material.materialPadding>>1U];
            response=eyeDiffuseResponse;incident=profile.rows[7].rgb;mainRadiance.rgb=profile.rows[8].rgb;
        } else if(projectedLighting) {
            PackedMaterialSurfaceProfile profile=materialSurfaceProfiles.profiles[material.materialPadding>>1U];
            hairShadowScale=profile.rows[5].w;
            response=hairDiffuseResponse;
            incident=profile.rows[10].rgb;mainRadiance.rgb=profile.rows[11].rgb;
        } else {
            response=materialNprDiffuseResponse(baseColor,metallic,classRampRgba,nprBaseAo,visibility,nprMainShadowVisibility,shadedNormal,viewDirection);
            PackedMaterialSurfaceProfile profile=materialSurfaceProfiles.profiles[material.materialPadding>>1U];
            if(profile.rows[10].w>.5) {
                incident=profile.rows[10].rgb;mainRadiance.rgb=profile.rows[11].rgb;
            }
        }
        if(camera.nprGainFloor.w>.5){
            vec3 envNormal=indirectDiffuseNormal;float angle=camera.clusterLighting.z;
            envNormal.xz=mat2(cos(angle),sin(angle),-sin(angle),cos(angle))*envNormal.xz;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
            incident=textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(envNormal),float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1)).rgb*(globalDiffuseEnvironment?globalEnvironmentIntensity:camera.clusterLighting.y);
            if(camera.irradianceDimensionsEnabled.w>.5&&!globalDiffuseEnvironment){vec4 volume=evaluateIrradianceVolume(worldPosition,indirectDiffuseNormal,false);incident=mix(incident,volume.rgb,volume.w);}
#else
            incident=textureLod(AZ_TEX_ENVIRONMENT,directionToEquirectangular(envNormal),float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1)).rgb*camera.clusterLighting.y;
            if(camera.irradianceDimensionsEnabled.w>.5){vec4 volume=evaluateIrradianceVolume(worldPosition,indirectDiffuseNormal,false);incident=mix(incident,volume.rgb,volume.w);}
#endif
        }
        CharacterDiffuseIllumination illumination=characterDiffuseIllumination(indirectDiffuseNormal,incident,mainRadiance,
            camera.nprDirectionBias,camera.nprGainFloor,camera.nprComposition,camera.nprAmbientColor.a,
            physicalAo*camera.nprLightingParameters.z,response.litMask,visibility);

#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        if (viewRampLayer) {
            float indirectWeight=clamp(physicalAo*camera.nprLightingParameters.z,0.5,1.5);
            float viewMask=response.aoMask;
            viewMask*=textureLod(AZ_TEX_STYLE_MASK,vec2(specularRampDot(shadedNormal,-camera.cameraForward.xyz)*.5+.5,.5),0).a;
            float specularMask=mix(viewMask,response.litMask,visibility);
            float specularVisibility=mix(camera.nprLightingParameters.w,1.0,specularMask);
            sceneReflectionResponse*=indirectWeight*specularVisibility*camera.nprComposition.y;
            vec4 localAmbient=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[10];
            if(localAmbient.w>.5)sceneReflectionResponse*=localAmbient.rgb;
        }
#endif
        vec3 combinedAmbient=response.color*illumination.ambient;
        vec3 combinedDirect=response.color*illumination.direct+clusteredDiffuse-(projectedLighting?sceneMainDiffuse:vec3(0));
        if(eyeNpr) {
            combinedAmbient*=eyeAlphaMultiplier;
            vec3 eyeMainDirect=response.color*illumination.direct*eyeAlphaMultiplier;
            eyeHostMatcap=characterEyeMatcap(eyeMatcap,eyeProfile.matcap,eyeViewRampAlpha,classRampRgba.a,
                visibility,eyeProfile.shape.w,illumination.ambient+illumination.direct)*(1.0-eyeCoordinates.whiteMask);
            float saturation=characterEyeMainSaturation(combinedAmbient+eyeMainDirect+eyeHostMatcap);
            combinedAmbient=characterDiffuseSaturation(combinedAmbient,saturation);
            combinedDirect=characterDiffuseSaturation(eyeMainDirect,saturation)+clusteredDiffuse*eyeAlphaMultiplier;
            eyeHostMatcap=characterDiffuseSaturation(eyeHostMatcap,saturation);
        }
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        float faceMainSaturation=1.0;
        vec3 faceHighlight=vec3(0);
        if(dualFaceSdf) {
            vec4 highlightProfile=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[12];
            if(highlightProfile.z>.5&&!(qaEffectMode==5&&qaEffectDisabled)) {
                mat3 headFrame=mat3(instanceFaceFrame);
                vec2 viewOffset=vec2(dot(viewDirection,normalize(headFrame[0])),
                    -dot(viewDirection,normalize(headFrame[1])))*highlightProfile.xy;
                faceHighlight=texture(AZ_TEX_SPECULAR_EMISSIVE,textureCoordinate+viewOffset).rgb
                    *(illumination.ambient+illumination.direct);
                directSpecular+=faceHighlight;
                beautyColor+=faceHighlight;
            }
            if(highlightProfile.w>.5) {
                vec3 mainColor=response.color*(illumination.ambient+illumination.direct)+faceHighlight;
                faceMainSaturation=characterMainBrightnessSaturation(mainColor);
                beautyColor+=characterDiffuseSaturation(mainColor,faceMainSaturation)-mainColor;
            }
        }
#endif
        sceneMainDiffuse=response.color*illumination.direct;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        if(nprDiffuse&&AZURE_MATERIAL_CLASS==1U&&AZURE_ALPHA_MODE==0
            &&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[12].w>.5) {
            float saturation=characterMainBrightnessSaturation(combinedAmbient+sceneMainDiffuse);
            combinedAmbient=characterDiffuseSaturation(combinedAmbient,saturation);
            vec3 saturatedMain=characterDiffuseSaturation(sceneMainDiffuse,saturation);
            combinedDirect+=saturatedMain-sceneMainDiffuse;
            sceneMainDiffuse=saturatedMain;
        }
#endif
        beautyColor+=combinedAmbient+combinedDirect-ambientDiffuse-directDiffuse;
        ambientDiffuse=combinedAmbient;directDiffuse=combinedDirect;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        if(faceMainSaturation>1.0) {
            ambientDiffuse=characterDiffuseSaturation(ambientDiffuse,faceMainSaturation);
            vec3 adjustedMain=characterDiffuseSaturation(sceneMainDiffuse,faceMainSaturation);
            directDiffuse+=adjustedMain-sceneMainDiffuse;
            sceneMainDiffuse=adjustedMain;
            directSpecular+=characterDiffuseSaturation(faceHighlight,faceMainSaturation)-faceHighlight;
        }
#endif
        if(specularRamp&&!(qaEffectMode==5&&qaEffectDisabled)){
            float viewAlpha=textureLod(AZ_TEX_STYLE_MASK,
                vec2(specularRampDot(shadedNormal,-camera.cameraForward.xyz)*.5+.5,.5),0).a;
            float fullDiffuse=specularRampFullDiffuse(viewAlpha,response.aoMask,response.litMask,visibility);
            vec4 rampIllumination=vec4(illumination.ambient+illumination.direct,mainRadiance.a>0?1:0);
            vec3 mainSpecular=specularRampMain(rampReflectance,rampSample,rampSpecularLobe,fullDiffuse,
                rampIllumination,camera.nprLightingParameters.w)*material.styleParameters.z*dielectricSpecularWeight;
            directSpecular+=mainSpecular;beautyColor+=mainSpecular;
        }
        if(projectedLighting) {
            float weight=mix(hairViewAlpha*response.aoMask,response.litMask,visibility);
            float scale=mix(hairShadowScale,1.0,weight)*(.5+.5*weight);
            vec3 specularIllumination=(illumination.ambient+illumination.direct)*scale*material.featureParameters.y;
            vec3 primaryMain=mainHairPrimary*specularIllumination,secondaryMain=mainHairSecondary*specularIllumination;
            if(azureHairPixelIntegral&&(AZURE_MATERIAL_FEATURES&8388608U)!=0U&&mainHairAvailable){
                vec2 unusedLine;ProjectedHairIncident sampleLighting=ProjectedHairIncident(incident,
                    vec4(3,0,0,visibility),mainRadiance,1,physicalAo,projectedVisibility);
                CharacterProjectedHairEnergy energy=projectedHairResponseWeighted(viewDirection,lightDirection,true,false,sampleLighting,unusedLine);
                primaryMain=energy.primary;secondaryMain=energy.secondary;
            }
            vec3 primary=min(sceneHairPrimary+primaryMain,vec3(material.matcapColor.w));
            vec3 secondary=sceneHairSecondary+secondaryMain;
            if((projectedHairFlags&8U)!=0U) {
                mainHairPrimary=min(primaryMain,vec3(material.matcapColor.w));
                mainHairSecondary=secondaryMain;
            }
            beautyColor+=primary+secondary-kkSpecular-secondaryKkSpecular;
            kkSpecular=primary;secondaryKkSpecular=secondary;
        }
    }
    if(projectedHair&&materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[8].z>.5
        && (AZURE_VIEW_LEGACY_LIGHTING || camera.mainLightDirection.w > .5)) {
        vec2 line;projectedHairResponse(viewDirection,lightDirection,true,true,line);
        vec3 dark=ambientDiffuse*line.x;
        vec3 adjusted=mix(vec3(dot(dark,vec3(.212673,.715152,.072175))),dark,line.y);
        beautyColor+=adjusted-ambientDiffuse;ambientDiffuse=adjusted;
        if(materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[8].w>.5) {
            vec3 mainDiffuse = AZURE_VIEW_SCENE_LIGHTING ? sceneMainDiffuse : directDiffuse;
            vec3 adjustedMain=characterDiffuseSaturation(mainDiffuse*line.x,line.y);
            sceneMainDiffuse=adjustedMain;
            vec3 difference=adjustedMain-mainDiffuse;
            directDiffuse+=difference;beautyColor+=difference;
        }
    }
    if(projectedLighting&&(projectedHairFlags&8U)!=0U&&AZURE_NPR_LIGHTING>.5) {
        vec3 mainColor=ambientDiffuse+sceneMainDiffuse+mainHairPrimary+mainHairSecondary;
        float saturation=characterMainBrightnessSaturation(mainColor);
        beautyColor+=characterDiffuseSaturation(mainColor,saturation)-mainColor;
        vec3 adjustedMain=characterDiffuseSaturation(sceneMainDiffuse,saturation);
        vec3 adjustedPrimary=characterDiffuseSaturation(mainHairPrimary,saturation);
        vec3 adjustedSecondary=characterDiffuseSaturation(mainHairSecondary,saturation);
        ambientDiffuse=characterDiffuseSaturation(ambientDiffuse,saturation);
        directDiffuse+=adjustedMain-sceneMainDiffuse;
        kkSpecular+=adjustedPrimary-mainHairPrimary;
        secondaryKkSpecular+=adjustedSecondary-mainHairSecondary;
    }
    // Static irradiance replaces the sky/probe diffuse once. Keep specular,
    // dynamic direct lights, emission and dynamic bounce independent.
    if (bakedDiffuse) {
        vec3 irradiance = texture(AZ_TEX_STYLE_MASK, lightmapCoordinate).rgb * (-normalFlags.y - 1.0);
        // Imported lightmap charts can legally be present while their atlas is
        // empty or black. Keep those surfaces connected to the active sky so a
        // missing bake does not turn a window or room into a dead purple wall.
        if (dot(irradiance, vec3(0.2126, 0.7152, 0.0722)) < 0.012) {
            vec3 skyFallback = camera.skyColor.rgb * camera.skyParameters.y * 0.55;
            float horizonMix = clamp(abs(indirectDiffuseNormal.y), 0.0, 1.0);
            skyFallback *= mix(0.78, 1.0, horizonMix);
            irradiance = max(irradiance, skyFallback);
        }
        vec3 baked = diffuseColor * physicalAo * irradiance;
        AZURE_VIEW_REPLACE(beautyColor, ambientDiffuse, baked);
        if (qaIsolationMode == 25) qaIrradiance = irradiance;
    }
    // Transport of local diffuse and emitted light is additive to either
    // environment source. Apply once after the character lighting replacement.
    if((uint(camera.irradianceDimensionsEnabled.w+.5)&16u)!=0u &&
       !overlayMaterial && materialFeatureEnabled(262144U)<.5) {
        vec3 bounced=sampleDynamicIrradiance(worldPosition,indirectDiffuseNormal);
        vec3 response=(nprDiffuse?nprAmbientResponse:diffuseColor*physicalAo)*bounced;
        beautyColor+=response;
        ambientDiffuse+=response;
        if(qaIsolationMode==25)qaIrradiance+=bounced;
    }
#if defined(AZURE_PROBE_FIELD)
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    if(globalDiffuseEnvironment&&!globalReflectionEnvironment){
        // Scene reflection adaptation keeps its own incident-light source.
        // Selecting global diffuse changes only the material's diffuse term.
        reflectionDiffuseIncident=textureLod(AZ_TEX_ENVIRONMENT,
            directionToEquirectangular(indirectDiffuseNormal),float(textureQueryLevels(AZ_TEX_ENVIRONMENT)-1)).rgb*camera.clusterLighting.y;
        if(camera.irradianceDimensionsEnabled.w>.5){
            vec4 volume=evaluateIrradianceVolume(worldPosition,indirectDiffuseNormal,!(nprDiffuse||projectedLighting||eyeNpr));
            reflectionDiffuseIncident=mix(reflectionDiffuseIncident,volume.rgb,volume.w);
        }
    }
    if(camera.probeParameters.x>.5&&!globalReflectionEnvironment){
#else
    if(camera.probeParameters.x>.5
#if defined(AZURE_REFRACTION_ENDPOINT)
        && !skipReflectedLight
#endif
    ){
#endif
        float lastMip=float(textureQueryLevels(reflectionProbeTexture)-1);
        float lod=reflectionProbeLod(environmentRoughness,lastMip,vec3(camera.probeCenter.w,camera.probeHalfExtents.w,camera.probeCapture.w));
        vec3 radiance;
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        if(reflectionLayerPlusOne!=0U){
            if(viewRampLayer)lod=floor(lod+.5);
            vec2 uv=octahedralEnvironmentUv(reflectionDirection,probeFieldRows[2],probeFieldRows[3].x>.5);
            radiance=textureLod(reflectionProbeTexture,vec3(uv,float(reflectionLayerPlusOne-1U)),lod).rgb;
        }else
#endif
        radiance=reflectionProbeFieldRadiance(reflectionProbeTexture,worldPosition,reflectionDirection,indirectDiffuseNormal,
            dot(reflectionDiffuseIncident,vec3(.212673,.715152,.072175)),lod).rgb;
        sceneReflectionRadiance=radiance;
        vec3 blended=environmentResponse*radiance;
        if(sceneCharacter)blended*=material.styleParameters.z*dielectricSpecularWeight;
        if(qaEffectMode==5&&qaEffectDisabled)blended=vec3(0);
        if (AZURE_VIEW_SCENE_LIGHTING) blended = sceneReflectionResponse * radiance;
        AZURE_VIEW_REPLACE(beautyColor, ambientSpecular, blended);
    }
#else
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    if(camera.probeParameters.x>.5&&!globalReflectionEnvironment){
#else
    if(camera.probeParameters.x>.5
#if defined(AZURE_REFRACTION_ENDPOINT)
        && !skipReflectedLight
#endif
    ){
#endif
        vec3 edge=camera.probeHalfExtents.xyz-abs(worldPosition-camera.probeCenter.xyz);
        float distanceToEdge=min(edge.x,min(edge.y,edge.z));
        float weight=distanceToEdge>0.0?(camera.probeParameters.z>0.0?clamp(distanceToEdge/camera.probeParameters.z,0.0,1.0):1.0):0.0;
        if(weight>0.0){
            vec3 direction=reflectionDirection;
            if(camera.probeParameters.w>.5){
                vec3 safeDirection=mix(vec3(1e-8),direction,greaterThan(abs(direction),vec3(1e-8)));
                vec3 face=camera.probeCenter.xyz+mix(-camera.probeHalfExtents.xyz,camera.probeHalfExtents.xyz,greaterThanEqual(direction,vec3(0.0)));
                vec3 distances=mix(vec3(1e30),(face-worldPosition)/safeDirection,greaterThan(abs(direction),vec3(1e-8)));
                float exitDistance=min(distances.x,min(distances.y,distances.z));
                direction=worldPosition+reflectionDirection*exitDistance-camera.probeCapture.xyz;
            }
            float lastMip=float(textureQueryLevels(reflectionProbeTexture)-1);
            float probeLod=reflectionProbeLod(roughness,lastMip,vec3(camera.probeCenter.w,camera.probeHalfExtents.w,camera.probeCapture.w));
            vec3 localSpecular=environmentResponse*textureLod(reflectionProbeTexture,direction,probeLod).rgb*camera.probeParameters.y;
            if(sceneCharacter)localSpecular*=material.styleParameters.z*dielectricSpecularWeight;
            if(qaEffectMode==5 && qaEffectDisabled)localSpecular=vec3(0);
            vec3 blended=mix(ambientSpecular,localSpecular,weight);
            if (AZURE_VIEW_SCENE_LIGHTING) {
                vec3 localRadiance=textureLod(reflectionProbeTexture,direction,probeLod).rgb*camera.probeParameters.y;
                sceneReflectionRadiance=mix(sceneReflectionRadiance,localRadiance,weight);
                blended=sceneReflectionResponse*sceneReflectionRadiance;
            }
#if defined(AZURE_COMPUTED_MATERIAL_VIEW) && !defined(AZURE_OPAQUE_SNAPSHOT)
            if (azureOrdinaryOpaque) beautyColor = azureBeautyReplace(beautyColor, blended, ambientSpecular);
            else beautyColor += blended - ambientSpecular;
#elif defined(AZURE_STATIC_ISOLATION)
            beautyColor = azureBeautyReplace(beautyColor, blended, ambientSpecular);
#else
            beautyColor += blended - ambientSpecular;
#endif
            ambientSpecular=blended;
        }
    }
#endif
    // Planar coverage owns its own share of the specular lobe. Only the
    // remaining probe contribution may be replaced by a screen-space hit.
    // The same split is recorded for all cached and single-pass resolves.
    vec3 planarSpecular=vec3(0.0);
    float planarCoverage=0.0;
    if(camera.planarSurface.w>0 && microfacetSurface && !overlayMaterial && !(qaEffectMode==5 && qaEffectDisabled)) {
        vec4 reflected=samplePlanarRadiance(worldPosition,shadedNormal,roughness);
        if(reflected.a>0.0){
            planarCoverage=reflected.a;
            planarSpecular=sceneReflectionResponse*reflected.rgb*planarCoverage;
            sceneReflectionResponse*=1.0-planarCoverage;
            beautyColor+=planarSpecular-ambientSpecular*planarCoverage;
            ambientSpecular*=1.0-planarCoverage;
        }
    }
    // Both cached and uncached surfaces consume these terms exactly once.
    if (sceneCharacter && AZURE_MATERIAL_CLASS <= 4U && materialFeatureEnabled(262144U) < .5) {
        uint profileIndex = material.materialPadding >> 1U;
        vec4 detail = materialSurfaceProfiles.profiles[profileIndex].rows[18];
        if (detail.x > 0.) {
            vec3 color = materialSurfaceProfiles.profiles[profileIndex].rows[19].rgb;
            float visibility = mix(nprMainShadowVisibility, 1., camera.nprGainFloor.z);
            if (AZURE_MATERIAL_CLASS == 3U) {
                if (!(qaEffectMode == 3 && qaEffectDisabled)) {
                    vec3 key = camera.nprMainRadiance.rgb * camera.nprMainRadiance.w;
                    vec3 ring = azureAngelRing(detail, color, geometricNormal, shadedNormal, bitangent,
                        camera.cameraUp.xyz, viewDirection, lightDirection, halfDirection, key, visibility);
                    ring = min(ring, max(vec3(0.), vec3(material.matcapColor.w) - kkSpecular));
                    kkSpecular += ring;
                    beautyColor += ring;
                }
            } else if (!(qaEffectMode == 2 && qaEffectDisabled)) {
                vec3 attenuation = azureSoftShadow(detail, color, shadedNormal, lightDirection, visibility);
                beautyColor += (directDiffuse + ambientDiffuse) * (attenuation - 1.);
                directDiffuse *= attenuation;
                ambientDiffuse *= attenuation;
            }
        }
    }
#if defined(AZURE_OPAQUE_RADIANCE) && defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    storeOpaqueSurface(beautyColor, sceneReflectionResponse, ambientSpecular,
        microfacetSurface && !overlayMaterial && !eyeRadial && !multiplyComposite
        && characterBlend.a == 1.0 && outputAlpha == 1.0);
#endif
#if defined(AZURE_SURFACE_RADIANCE_REUSE) && defined(AZURE_OPAQUE_SNAPSHOT)
    azureStoreSurfaceRadiance(beautyColor,sceneReflectionResponse,sceneReflectionRadiance,ambientSpecular,characterBlend);
#endif
#if !defined(AZURE_OPAQUE_SNAPSHOT)
    if (AZURE_VIEW_SCENE_LIGHTING && AZURE_VIEW_SSR_ACTIVE && microfacetSurface
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        && !globalReflectionEnvironment && reflectionLayerPlusOne == 0U
#endif
#if defined(AZURE_REFRACTION_ENDPOINT)
        // Only the computed path uses image loads. Keep implicit derivatives
        // in the fragment tracing fallback independent of per-pixel alpha.
        && (camera.screenReflectionTrace.x <= 1.5 || !skipReflectedLight)
#endif
        &&!overlayMaterial&&!(qaEffectMode==5&&qaEffectDisabled)){
        vec4 screenReflection;
        if (AZURE_VIEW_SSR_COMPUTED)
            screenReflection=sampleComputedScreenReflection(AZURE_FRAGMENT_COORD.xy/vec2(textureSize(opaqueSceneColor,0)));
        else screenReflection=traceScreenSpaceReflection(opaqueSceneColor,overlaySceneDepth,
            camera.screenReflectionWorldToClip,camera.cameraPosition.xyz,camera.cameraForward.xyz,
            worldPosition,shadedNormal,reflectionDirection,roughness,
            camera.screenReflectionTrace,camera.screenReflectionQuality);
        vec3 radiance=mix(sceneReflectionRadiance,screenReflection.rgb,screenReflection.a);
        vec3 blended=sceneReflectionResponse*radiance;
        AZURE_VIEW_REPLACE(beautyColor, ambientSpecular, blended);
    }
    // Snapshot records keep the replaceable term. Final lighting diagnostics
    // and transparent refraction consume the combined specular contribution.
    if (planarCoverage>0.0) ambientSpecular+=planarSpecular;
    if(materialFeatureEnabled(1024U)>.5) {
        vec2 uv=AZURE_FRAGMENT_COORD.xy/camera.clusterDepth.zw;
        vec2 mapUv=textureCoordinate*material.styleParameters.xy+material.styleParameters.zw;
        vec2 offset;
        if(material.hairParameters.w>=1.0) {
            float seconds=camera.unlitTimeExposure.x;
            vec2 primary=refractionHeightSlope(AZ_TEX_STYLE_MASK,mapUv+fract(material.featureParameters.xy*seconds));
            vec2 secondary=refractionHeightSlope(AZ_TEX_HAIR_DATA,mapUv+fract(material.featureParameters.zw*seconds));
            offset=(primary+secondary*(material.hairParameters.w-1.0))*material.hairParameters.z;
        } else {
            offset=sceneRefractionOffset(texture(AZ_TEX_STYLE_MASK,mapUv).rg,material.hairParameters.z);
        }
        float depth=dot(worldPosition-camera.cameraPosition.xyz,camera.cameraForward.xyz);
        float fullDepth=texture(overlaySceneDepth,sceneRefractionMirrorUv(uv+offset)).r;
        float quarterDepth=texture(overlaySceneDepth,sceneRefractionMirrorUv(uv+offset*.25)).r;
        vec2 safeUv=sceneRefractionUv(uv,offset,fullDepth,quarterDepth,depth);
        // The shared snapshot uses a nearest sampler. Perform linear filtering
        // explicitly with mirrored texel addressing for this material model.
        ivec2 extent=textureSize(opaqueSceneColor,0);
        vec2 pixel=safeUv*vec2(extent)-.5;ivec2 first=ivec2(floor(pixel));vec2 f=fract(pixel);
        // The nearest depth can be behind the pane while a neighbouring
        // bilinear tap is in front. Filter coverage together with color.
        ivec2 depthExtent=textureSize(overlaySceneDepth,0);
        vec4 taps[4];
        float depthMargin=1.e-4*max(1.0,abs(depth));
        for(int tap=0;tap<4;++tap) {
            ivec2 p=first+ivec2(tap%2,tap/2);ivec2 period=extent*2;
            p=ivec2(mod(vec2(p),vec2(period)));p=min(p,period-1-p);
            ivec2 dp=ivec2((vec2(p)+.5)*vec2(depthExtent)/vec2(extent));
            float z=texelFetch(overlaySceneDepth,min(dp,depthExtent-1),0).r;
            bool occluded=z>0.0 && z+depthMargin<depth;
            taps[tap]=occluded?vec4(0.0):vec4(texelFetch(opaqueSceneColor,p,0).rgb,1.0);
        }
        vec4 filtered=mix(mix(taps[0],taps[1],f.x),mix(taps[2],taps[3],f.x),f.y);
        vec3 background=filtered.a>1.e-5 ? filtered.rgb/filtered.a :
            textureLod(opaqueSceneColor,uv,0.0).rgb;
        background*=material.matcapColor.rgb*material.hairParameters.y;
        // Keep the specified part of indirect specular on the surface. It
        // receives neither the transmitted tint nor its brightness scale.
        if (material.lamShadowColor.a > 0.0)
            background += ambientSpecular * material.lamShadowColor.a;
        beautyColor=sceneRefractionSurface(directDiffuse+ambientDiffuse,directSpecular+ambientSpecular,
            background,outputAlpha,material.hairParameters.x)+emissive;
    }
#endif
    if(materialFeatureEnabled(262144U)>.5) {
        // A public unlit surface consumes linear base color plus emission.
        // Lighting diagnostics describe energy actually used by this model.
        emissive=specularEmissive.rgb*material.emissiveStrength*materialFeatureEnabled(8U);
        if(qaEffectMode==6&&qaEffectDisabled)emissive=vec3(0);
        directDiffuse=vec3(0);ambientDiffuse=vec3(0);
        directSpecular=vec3(0);ambientSpecular=vec3(0);
        kkSpecular=vec3(0);secondaryKkSpecular=vec3(0);rimLighting=vec3(0);
        beautyColor=baseColor.rgb+emissive;
        if(materialFeatureEnabled(16777216U)>.5) {
            PackedMaterialSurfaceProfile p=materialSurfaceProfiles.profiles[material.materialPadding>>1U];
            vec4 layered=azureSampleUnlitSurface(p,baseColor);
            beautyColor=layered.rgb;outputAlpha=layered.a;emissive=layered.rgb;
            if(qaEffectMode==6&&qaEffectDisabled){beautyColor=vec3(0);emissive=vec3(0);}
        }
    }
    if(eyeRadial) {
        if (AZURE_VIEW_LEGACY_LIGHTING) {
            vec4 ramp=textureLod(AZ_TEX_STYLE_MASK,vec2(dot(shadedNormal,lightDirection)*.5+.5,.5),0.0);
            vec3 illumination=keyColor*camera.showcaseParameters.y*keyVisibility*max(dot(shadedNormal,lightDirection),0.0);
            eyeHostDiffuse=baseColor.rgb*eyeDiffuseMultiplier*ramp.rgb*illumination*eyeAlphaMultiplier;
            eyeHostMatcap=characterEyeMatcap(eyeMatcap,eyeProfile.matcap,eyeViewRampAlpha,ramp.a,
                1.0-shadowVisibility,eyeProfile.shape.w,illumination);
        }
        if(!eyeNpr){directDiffuse=eyeHostDiffuse;ambientDiffuse=vec3(0);}
        directSpecular=eyeHostMatcap;ambientSpecular=vec3(0);
        kkSpecular=vec3(0);secondaryKkSpecular=vec3(0);rimLighting=eyeNpr?sceneRim:vec3(0);
        emissive=characterEyeDirect(baseColor,eyeCoordinates.whiteMask,eyeProfile.highlight.rgb,
            eyeProfile.scattering.rgb,eyeProfile.directWeights.rgb,eyeProfile.shape.z);
        beautyColor=directDiffuse+ambientDiffuse+directSpecular+emissive+rimLighting;
        outputAlpha=1.0;
    }
    if(multiplyComposite)beautyColor=baseColor.rgb;
    if(characterBlend.a<1.0) {
        beautyColor=beautyColor*characterBlend.a+characterBlend.rgb;
        directDiffuse=directDiffuse*characterBlend.a+characterBlend.rgb;
        ambientDiffuse*=characterBlend.a;directSpecular*=characterBlend.a;ambientSpecular*=characterBlend.a;
        kkSpecular*=characterBlend.a;secondaryKkSpecular*=characterBlend.a;rimLighting*=characterBlend.a;emissive*=characterBlend.a;
    }
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    if(!azureOrdinaryOpaque&&materialFeatureEnabled(262144U)<.5&&AZURE_MATERIAL_CLASS<=5U&&AZURE_MATERIAL_CLASS!=3U) {
        uint profileIndex=material.materialPadding>>1U;
        vec4 adjustment=materialSurfaceProfiles.profiles[profileIndex].rows[13];
        if(adjustment.w>.5) {
            vec4 tint=materialSurfaceProfiles.profiles[profileIndex].rows[14];
            if(any(notEqual(adjustment.xyz,vec3(1.0)))||tint.a!=0.0) {
                beautyColor=characterDiffuseSaturation(beautyColor,adjustment.z);
                beautyColor=(beautyColor-.5)*adjustment.y+.5;
                beautyColor=mix(beautyColor*adjustment.x,tint.rgb,tint.a);
            }
            if(!(qaEffectMode==4&&qaEffectDisabled)) {
                vec4 rim=materialSurfaceProfiles.profiles[profileIndex].rows[15];
                float rimWidth=materialSurfaceProfiles.profiles[profileIndex].rows[16].x;
                float facing=1.0-abs(dot(shadedNormal,viewDirection));
                vec3 contribution=rim.rgb*(rim.w*smoothstep(rimWidth,1.0,facing));
                beautyColor+=contribution;
                rimLighting+=contribution;
            }
        }
    }
#endif
    float radianceScale=azureMaterialRadianceScale();
    if(radianceScale!=1.0) {
        beautyColor*=radianceScale;
        directDiffuse*=radianceScale;ambientDiffuse*=radianceScale;
        directSpecular*=radianceScale;ambientSpecular*=radianceScale;
        kkSpecular*=radianceScale;secondaryKkSpecular*=radianceScale;
        rimLighting*=radianceScale;emissive*=radianceScale;
    }
    vec3 qaColor = beautyColor;
    if (qaIsolationMode == 1) {
        qaColor = baseColor.rgb;
    } else if (qaIsolationMode == 2) {
        qaColor = mix(vec3(diffuse), classRamp, toonWeight);
    } else if (qaIsolationMode == 3) {
        qaColor = vec3(shadowVisibility);
    } else if (qaIsolationMode == 4) {
        qaColor = (kkSpecular + secondaryKkSpecular) * 3.0;
    } else if (qaIsolationMode == 5) {
        qaColor = rimLighting * 3.0;
    } else if (qaIsolationMode == 6) {
        qaColor = (ambientSpecular + directSpecular) * 3.0;
    } else if (qaIsolationMode == 7) {
        qaColor = emissive;
    } else if (qaIsolationMode == 8) {
        qaColor = materialClassColor(AZURE_MATERIAL_CLASS);
    } else if (qaIsolationMode == 9) {
        qaColor = vec3(styleMask);
    } else if (qaIsolationMode == 10) {
        qaColor = ambientDiffuse;
    } else if (qaIsolationMode == 11) {
        qaColor = directDiffuse;
    } else if (qaIsolationMode == 12) {
        qaColor = clamp(
            (vec3(1.0) - lamShadowTint * aoShadowTint) * 5.0,
            vec3(0.0),
            vec3(1.0));
    } else if (qaIsolationMode == 13) {
        qaColor = AZURE_MATERIAL_CLASS == 2U
            ? mix(vec3(0.04), vec3(faceIllumination), faceSdfSample.a)
            : vec3(0.0);
    } else if (qaIsolationMode == 14) {
        qaColor = overlayMaterial ? baseColor.rgb : vec3(0.0);
    } else if (qaIsolationMode == 16) {
        qaColor = vec3(eyebrowRegion > 0.5 ? 1.0 : 0.0);
        if (overlayMaterial) outputAlpha = eyebrowRegion > 0.5 ? 1.0 : 0.0;
    } else if (qaIsolationMode == 17) {
        qaColor = vec3(roughness);
    } else if (qaIsolationMode == 18) {
        qaColor = vec3(metallic);
    } else if (qaIsolationMode == 19) {
        qaColor = directSpecular;
    } else if (qaIsolationMode == 20) {
        qaColor = ambientSpecular;
    } else if (qaIsolationMode == 21) {
        qaColor = shadedNormal * 0.5 + 0.5;
    } else if (qaIsolationMode == 22) {
        qaColor = materialFeatureEnabled(4096U)>0.5
            ? sampleShadowColorLut(AZ_TEX_SHADOW_COLOR_LUT,baseColor.rgb)
            : vec3(0);
    } else if (qaIsolationMode == 23) {
        qaColor = vec3(materialObjectVisibility(shadedNormal));
    } else if (qaIsolationMode == 24) {
        qaColor = vec3(physicalAo);
    } else if (qaIsolationMode == 25) {
        qaColor = qaIrradiance;
    }
#if !defined(AZURE_OPAQUE_SNAPSHOT)
    if (materialFeatureEnabled(256U) > 0.5) {
        vec2 uv=AZURE_FRAGMENT_COORD.xy/camera.clusterDepth.zw;
        float sceneDepth=texture(overlaySceneDepth,uv).r;
        outputAlpha=clamp(1.0-sceneDepth/max(material.featureParameters.z,.001),0.0,1.0)*material.featureParameters.y;
        if (overlayDisabled) outputAlpha=0.0;
        vec3 scene=texture(opaqueSceneColor,uv).rgb;
        vec3 hsv=rgbToHsv(scene)*vec3(material.featureParameters.x,material.styleParameters.w,material.featureParameters.w);
        qaColor=hsvToRgb(hsv)*material.styleParameters.rgb;
    }
#endif
    float compositeCoverage=overlayDisabled?0.0:clamp(outputAlpha*material.nodeOpacity,0.0,1.0);
    outputColor = vec4(qaColor, outputAlpha);
    if ((material.materialPadding & AZURE_SELECTED_PADDING) != 0U) {
        outputColor.rgb = mix(outputColor.rgb, vec3(0.96, 0.62, 0.10), 0.42);
        outputColor.a = 1.0;
    }
    if (AZURE_ALPHA_MODE == 2) outputColor.a *= material.nodeOpacity;
    if(multiplyComposite) {
        vec4 compositeProfile=materialSurfaceProfiles.profiles[material.materialPadding>>1U].rows[20];
#if !defined(AZURE_OPAQUE_SNAPSHOT)
        if (compositeProfile.x>.5) {
            ivec2 pixel=ivec2(AZURE_FRAGMENT_COORD.xy);
            float receiverCode=texelFetch(opaqueSceneColor,pixel,0).a;
#if defined(AZURE_GEOMETRY_SAMPLES)
            uint requiredReceiver=compositeProfile.x<1.5?0u:2u;
            uint sampleReceiver=(uint(receiverCode)>>(2*gl_SampleID))&3u;
            if(sampleReceiver!=requiredReceiver)discard;
#else
            bool receiverMatches=compositeProfile.x<1.5?receiverCode<=.5:receiverCode>1.5;
            if(!receiverMatches || texelFetch(overlaySceneDepth,pixel,0).r>=100000.0)discard;
#endif
        }
#endif
        compositeCoverage*=compositeProfile.y;
        if(compositeProfile.w>.5&&compositeCoverage<=0.0)discard;
#if defined(AZURE_FACE_RECEIVER_DEPTH)
        if (compositeProfile.w > 0.5 && compositeProfile.x > 1.5) {
            ivec2 pixel = ivec2(AZURE_FRAGMENT_COORD.xy);
            ivec2 extent = textureSize(opaqueSceneColor, 0);
            if (all(greaterThan(pixel, ivec2(0))) && all(lessThan(pixel, extent - ivec2(1)))) {
                const ivec2 dx = ivec2(1, 0);
                const ivec2 dy = ivec2(0, 1);
                bool row = texelFetch(opaqueSceneColor, pixel - dx, 0).a > 1.5 &&
                           texelFetch(opaqueSceneColor, pixel + dx, 0).a > 1.5;
                bool column = texelFetch(opaqueSceneColor, pixel - dy, 0).a > 1.5 &&
                              texelFetch(opaqueSceneColor, pixel + dy, 0).a > 1.5;
                // Keep the receiver silhouette at its rasterized depth.
                if (row || column) {
                    uint depth = floatBitsToUint(gl_FragCoord.z);
                    gl_FragDepth = uintBitsToFloat(max(depth, 2u) - 2u);
                }
            }
        }
#endif
        outputColor.rgb=mix(vec3(1.0),outputColor.rgb,compositeCoverage);
#if !defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_GEOMETRY_SAMPLES)
        // Quantize the eye receiver product before fixed-function multiplication.
        if (compositeProfile.x > 0.5 && compositeProfile.x < 1.5 && qaIsolationMode == 0) {
            ivec2 pixel = ivec2(AZURE_FRAGMENT_COORD.xy);
            vec3 receiver = texelFetch(opaqueSceneColor, pixel, 0).rgb;
            vec3 stored = azureMaterialOutputPrecision(vec4(receiver * outputColor.rgb, 0), true).rgb;
            outputColor.rgb = mix(outputColor.rgb, stored / max(receiver, vec3(1e-6)),
                                 greaterThan(receiver, vec3(1e-6)));
        }
#endif

        outputColor.a=0.0;
    }
#if !defined(AZURE_OPAQUE_SNAPSHOT)
    azureWriteDisplayMask(outputColor.a);
#endif
    outputColor=azureMaterialOutputPrecision(outputColor,materialFeatureEnabled(67108864U)>.5 || (framedEye&&qaIsolationMode==0));
#if defined(AZURE_OPAQUE_RADIANCE) && defined(AZURE_OPAQUE_SNAPSHOT) && defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
    // The snapshot already includes the character blend, rim and radiance scale.
    // A nonlinear colour adjustment after reflection requires the full path.
    bool screen = microfacetSurface && !globalReflectionEnvironment && reflectionLayerPlusOne == 0U;
    uint surface = material.materialPadding >> 1U;
    vec4 adjustment = materialSurfaceProfiles.profiles[surface].rows[13];
    bool linear = adjustment.w <= .5 || (all(equal(adjustment.xyz,vec3(1.0)))
        && materialSurfaceProfiles.profiles[surface].rows[14].a == 0.0);
    uint pixel;
    uvec4 key;
    if (!gl_HelperInvocation && opaqueSurfaceAddress(pixel,key)) {
        storeOpaqueRecord(pixel, key, outputColor.rgb,
            screen ? sceneReflectionResponse * characterBlend.a * radianceScale : vec3(0.0),
            screen ? ambientSpecular : vec3(0.0),
            opaqueSurfaceEnabled() && sceneCharacter && (!screen || linear)
            && !overlayMaterial && !eyeRadial && !multiplyComposite && outputColor.a == 1.0);
    }
#endif
    float innerOutlineParticipation =
        (1.0 - platformMask)
        * (overlayMaterial ? 0.0 : 1.0)
        * material.featureParameters.x
        * mix(
            1.0,
            0.68,
            max(hairActive, clamp(material.matcapColor.a, 0.0, 1.0)));
    if (AZURE_VIEW_SCENE_LIGHTING && !sceneCharacter) innerOutlineParticipation = 0.0;
    vec3 innerOutlineNormal = geometricNormal;
#if defined(AZURE_OPAQUE_SNAPSHOT)
    // Snapshot alpha identifies the opaque receiver, independently of scene colour.
    if(AZURE_MATERIAL_CLASS==6U)outputColor.a=0.0;
    if(AZURE_MATERIAL_CLASS==2U)outputColor.a=2.0;
    vec3 snapshotNormal=shadedNormal;
    if(projectedHair&&(projectedHairFlags&4U)!=0U) {
        ProjectedHairProfile p=loadProjectedHairSurfaceProfile(material.materialPadding>>1U);
        snapshotNormal=projectedHairNormal(vec2(normalSample.r,1.0-normalSample.g),p.edgeNormalDirection.w,p.objectY.w)*(gl_FrontFacing?1.0:-1.0);
    }
    outputNormal=encodeReflectionSurface(dot(worldPosition-camera.cameraPosition.xyz,camera.cameraForward.xyz),snapshotNormal,microfacetSurface&&!overlayMaterial?roughness:1.0);
#if !defined(AZURE_GEOMETRY_SAMPLES) && !defined(AZURE_SURFACE_RADIANCE_REUSE)
    outputSinglePassNormal=vec4(innerOutlineNormal*0.5+0.5,innerOutlineParticipation);
    bool singlePassSsr=AZURE_SCENE_LIGHTING>.5&&camera.screenReflectionTrace.x>1.5
        &&microfacetSurface&&!overlayMaterial&&materialFeatureEnabled(262144U)<=.5
        &&!(qaEffectMode==5&&qaEffectDisabled)
#if defined(AZURE_EXTENDED_MATERIAL_LIGHTING)
        &&!globalReflectionEnvironment&&reflectionLayerPlusOne==0U
#endif
        ;
    // FP16 receiver codes 0, 1 and 2 retain their 0.5 and 1.5 classification thresholds.
    if (deferScreenRim) outputColor.a = outputColor.a == 0.0 ? -0.25 : outputColor.a + 0.25;
    outputSinglePassSsrResponse=vec4(
        singlePassSsr?sceneReflectionResponse*characterBlend.a*radianceScale:vec3(0.0),
        azureSnapshotResponseAlpha(singlePassSsr) + (deferScreenRim ? 4.0 : 0.0));
    outputSinglePassSsrAmbient=vec4(
        singlePassSsr?ambientSpecular:vec3(0.0),
        (materialFeatureEnabled(67108864U)>.5||(framedEye&&qaIsolationMode==0))?1.0:0.0);
#endif
#else
    outputNormal = vec4(
        innerOutlineNormal * 0.5 + 0.5,
        innerOutlineParticipation);
#endif
}
#endif

#version 450
#extension GL_GOOGLE_include_directive : require
#include "fragment_sampling.glsl"
#include "sky.glsl"
#include "sky_layers.glsl"
#include "world_background.glsl"

#include "surface_camera_fields.glsl"
layout(std140, set = 2, binding = 6) uniform SkyDetailUniforms {
    SkyDetail skyDetail;
} azureSkyDetail;

// The background samples the equirect environment so external HDR assets are
// visible in the backdrop. Bindless layout: slot 0 of the global array.
#if defined(AZURE_BINDLESS)
layout(set=1, binding = 1) uniform sampler2D textureArray[];
#define AZ_TEX_ENVIRONMENT textureArray[0u]
#else
layout(set=1, binding = 4) uniform sampler2D environmentTexture;
#define AZ_TEX_ENVIRONMENT environmentTexture
#endif

layout(location = 0) AZURE_SAMPLE in vec2 screenUv;
layout(location = 0) out vec4 outputColor;
layout(location = 1) out vec4 outputNormal;

vec2 directionToEquirectangular(vec3 direction) {
    const float pi = 3.14159265358979323846;
    vec3 normalizedDirection = normalize(direction);
    float u = atan(normalizedDirection.z, normalizedDirection.x) * 0.5 / pi + 0.5;
    float v = acos(clamp(normalizedDirection.y, -1.0, 1.0)) / pi;
    return vec2(u, v);
}

vec3 showcaseBackdrop() {
    vec2 uv = clamp(screenUv, vec2(0.0), vec2(1.0));
    float vertical = smoothstep(0.0, 1.0, uv.y);
    float preset = floor(azureSurfaceView.showcaseParameters.x + 0.5);
    vec3 color;
    if (preset == 4.0) {
        vec3 bottomColor = vec3(0.002, 0.003, 0.005);
        vec3 topColor = vec3(0.008, 0.010, 0.014);
        color = mix(bottomColor, topColor, vertical);
    } else if (preset == 3.0) {
        vec3 bottomColor = vec3(0.008, 0.012, 0.018);
        vec3 topColor = vec3(0.024, 0.032, 0.044);
        color = mix(bottomColor, topColor, vertical);
        vec2 haloOffset = (uv - vec2(0.50, 0.56)) * vec2(1.0, 0.82);
        float halo = exp(-dot(haloOffset, haloOffset) * 5.6);
        color += vec3(0.010, 0.018, 0.030) * halo;
    } else if (preset == 1.0) {
        vec3 bottomColor = vec3(0.030, 0.035, 0.038);
        vec3 topColor = vec3(0.075, 0.082, 0.086);
        color = mix(bottomColor, topColor, vertical);
        vec2 haloOffset = (uv - vec2(0.50, 0.51)) * vec2(0.92, 0.72);
        float halo = exp(-dot(haloOffset, haloOffset) * 5.2);
        color += vec3(0.050, 0.057, 0.058) * halo;
        float floorSeparation = smoothstep(0.30, 0.44, 1.0 - uv.y);
        color += vec3(0.010, 0.012, 0.012) * floorSeparation;
    } else if (preset == 2.0) {
        vec3 bottomColor = vec3(0.030, 0.034, 0.040);
        vec3 topColor = vec3(0.080, 0.086, 0.092);
        color = mix(bottomColor, topColor, vertical);
        vec2 haloOffset = (uv - vec2(0.50, 0.55)) * vec2(1.0, 0.82);
        float halo = exp(-dot(haloOffset, haloOffset) * 5.0);
        color += vec3(0.020, 0.022, 0.024) * halo;
    } else {
        vec3 bottomColor = vec3(0.010, 0.016, 0.028);
        vec3 topColor = vec3(0.038, 0.060, 0.080);
        color = mix(bottomColor, topColor, vertical);
        vec2 haloOffset = (uv - vec2(0.50, 0.56)) * vec2(1.05, 0.82);
        float halo = exp(-dot(haloOffset, haloOffset) * 5.2);
        color += vec3(0.038, 0.016, 0.028) * halo;
    }

    if (azureSurfaceView.qaParameters.x > 0.5) {
        color = vec3(0.018, 0.024, 0.040);
    }

    // Sample the shared HDR environment (equirect) as the backdrop. The
    // procedural gradient above remains as a subtle tint fallback so the
    // environment stays visible without overpowering the subject.
    vec2 envUv = directionToEquirectangular(
        normalize(vec3(
            uv.x * 2.0 - 1.0,
            uv.y * 2.0 - 1.0,
            1.0)));
    vec3 environmentColor = texture(AZ_TEX_ENVIRONMENT, envUv).rgb * 1.15;
    float environmentMix = preset == 1.0 ? 0.82 : 0.88;
    color = mix(color, environmentColor, environmentMix);

    vec2 vignetteOffset = uv - vec2(0.5);
    float vignette = smoothstep(0.20, 0.78, dot(vignetteOffset, vignetteOffset));
    float vignetteFloor = preset == 1.0 ? 0.92 : (preset == 2.0 ? 0.82 : 0.68);
    color *= mix(1.0, vignetteFloor, vignette);
    return color;
}

// Infinite sky uses orientation and projection, never camera translation.
void main() {
    if (azureSky.skyForward.w > 0.5) {
        // An untextured studio cyclorama. Reflection and ambient maps remain
        // available to the materials independently of this painted backdrop.
        vec2 xy = (screenUv - vec2(0.5, 0.44)) * vec2(1.62, 1.0);
        float pool = exp(-dot(xy, xy) * 3.25);
        float softbox = smoothstep(-0.75, 0.75, xy.x - xy.y * 0.62);
        vec3 tint = mix(vec3(1.26, 0.85, 0.92), vec3(0.69, 1.02, 1.42), softbox);
        vec3 color = azureSky.skyColor.rgb * azureSky.skyParameters.y * (0.125 + 0.875 * pool);
        outputColor = vec4(color * tint, 1.0);
        outputNormal = vec4(0.5, 0.5, 1.0, 0.0);
        return;
    }
    if (azureSky.skyParameters.w > 0.5) {
        outputColor = vec4(showcaseBackdrop(), 1.0);
        outputNormal = vec4(0.5, 0.5, 1.0, 0.0);
        return;
    }
    vec3 direction=normalize(azureSky.skyForward.xyz
        +(screenUv.x*2.0-1.0)*azureSky.skyRight.xyz
        +(1.0-screenUv.y*2.0)*azureSky.skyUp.xyz);
    float angle=azureSky.skyParameters.z;
    direction.xz=mat2(cos(angle),sin(angle),-sin(angle),cos(angle))*direction.xz;
    vec3 color;
    if(azureSky.skyParameters.x>1.5){
        color=azureSky.skyColor.rgb;
    }else if(azureSky.skyParameters.x>.5){
        color=azureWorldBackground(AZ_TEX_ENVIRONMENT,directionToEquirectangular(direction),
                                   azureSky.skyColor,azureSky.skyRight.w,azureSky.skyParameters.y);
    }else if(azureSky.skyRight.w>=1.0){
        color=azureLayeredSky(direction,azureSky.skyColor.rgb,azureSky.skyRight.w-1.0,
                              azureSky.skyColor.w,azureSky.skyUp.w, azureSkyDetail.skyDetail, screenUv);
    }else{
        color=azureProceduralSky(direction);
    }
    if (azureSky.skyParameters.x < .5 || azureSky.skyParameters.x > 1.5) color *= azureSky.skyParameters.y;
    outputColor=vec4(color,1.0);
    outputNormal=vec4(.5,.5,1.0,0.0);
}

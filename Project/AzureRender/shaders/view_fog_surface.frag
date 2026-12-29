#version 450
#extension GL_GOOGLE_include_directive : require
#include "view_fog.glsl"
#if defined(AZURE_FOG_SAMPLES)
layout(set=1, binding=36) uniform sampler2DMS sceneLinearDepth;
#else
layout(set=1, binding=18) uniform sampler2D sceneLinearDepth;
#endif
layout(constant_id=0) const bool scatterPass=false;
layout(location=0) in vec2 screenUv;
layout(location=0) out vec4 outColor;
void main(){
#if defined(AZURE_FOG_SAMPLES)
    ivec2 size=textureSize(sceneLinearDepth);
    float depth=texelFetch(sceneLinearDepth,clamp(ivec2(gl_FragCoord.xy),ivec2(0),size-1),gl_SampleID).r;
#else
    ivec2 size=textureSize(sceneLinearDepth,0);
    float depth=texelFetch(sceneLinearDepth,clamp(ivec2(screenUv*vec2(size)),ivec2(0),size-1),0).r;
#endif
    if(depth>=100000.0){
        depth=viewFogRows[5].w;
        if(depth<=0.0)discard;
    }
    AzureFogTransport fog=azureSampleViewFog(gl_FragCoord.xy,depth);
    outColor=vec4(scatterPass?fog.scattering:fog.transmittance,1);
}

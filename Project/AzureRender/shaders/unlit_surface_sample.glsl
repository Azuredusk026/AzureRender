#ifndef AZURE_UNLIT_SURFACE_SAMPLE_GLSL
#define AZURE_UNLIT_SURFACE_SAMPLE_GLSL
#include "noise_band.glsl"
vec4 azureSampleUnlitSurface(PackedMaterialSurfaceProfile p,out vec4 baseColor){
    float tau=p.rows[5].x*azureView.cameraForward.w+p.rows[5].y;
    vec2 baseUv=azureUnlitLayerUv(textureCoordinate,p.rows[0],p.rows[1],p.rows[2].xy,tau);
    bool band = p.rows[16].z > 1.5;
    if(!band && p.rows[16].z>.5) {
        vec4 noise=texture(AZ_TEX_SPECULAR_EMISSIVE,azureUnlitLayerUv(textureCoordinate,p.rows[17],p.rows[18],p.rows[19].xy,tau));
        baseUv+=azureUnlitBaseUvDistortion(noise,p.rows[19].z,p.rows[20]);
    }
    vec4 layerBase=band ? azureSampleNoiseBand(worldPosition,tau,p.rows[17],p.rows[18],p.rows[19].xyz,p.rows[20])
                        : texture(AZ_TEX_BASE_COLOR,baseUv);
    vec4 second=vec4(1);
    if(p.rows[9].z>.5)second=texture(AZ_TEX_STYLE_MASK,azureUnlitLayerUv(textureCoordinate,p.rows[3],p.rows[4],p.rows[2].zw,tau));
    float soft=1.0;
    float effectDepth=dot(worldPosition-azureView.cameraPosition.xyz,azureView.cameraForward.xyz);
#if !defined(AZURE_OPAQUE_SNAPSHOT)
    if(p.rows[9].w>.5) {
        float sceneDepth=texture(overlaySceneDepth,AZURE_FRAGMENT_COORD.xy/azureView.clipViewport.zw).r;
        soft=azureUnlitSoftIntersection(sceneDepth,effectDepth,p.rows[5].z,p.rows[5].w);
    }
#endif
    soft*=azureUnlitViewDepthFade(effectDepth,p.rows[10],p.rows[11].x);
    vec4 coverage=vec4(1);

    vec3 projectiveRow=vec3(azureView.worldToClip[0].w,azureView.worldToClip[1].w,azureView.worldToClip[2].w);
    vec3 viewDirection=dot(projectiveRow,projectiveRow)<1e-12?-azureView.cameraForward.xyz:normalize(azureView.cameraPosition.xyz-worldPosition);
    if(p.rows[11].w>.5){
        vec2 uv;
        if(p.rows[22].y>.5){
            bool ortho=dot(projectiveRow,projectiveRow)<1e-12;
            vec3 ray=-viewDirection;
            vec3 eye=ortho?worldPosition-ray*effectDepth:azureView.cameraPosition.xyz;
            vec3 normal=p.rows[21].yzw;
            float denominator=dot(normal,ray);
            float t=dot(normal,p.rows[13].xyz-eye)/(abs(denominator)>1e-7?denominator:1.0);
            vec3 delta=eye+t*ray-p.rows[13].xyz;
            uv=vec2(dot(delta,p.rows[14].xyz),dot(delta,vec3(p.rows[15].xy,p.rows[13].w)));
            float depth=t*dot(ray,azureView.cameraForward.xyz);
            if(abs(denominator)<=1e-7 || depth<azureView.clipViewport.x || depth>azureView.clipViewport.y
                || any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))))soft=0.0;
        }else uv=azureUnlitLayerUv(textureCoordinate,p.rows[13],p.rows[14],p.rows[15].xy,tau);
        coverage=texture(AZ_TEX_SHADOW_COLOR_LUT,uv);
    }
    vec4 layered=azureUnlitLayerColor(layerBase,second,p.rows,soft,azureSurfaceView.unlitGrade.x,azureSurfaceView.unlitGrade.y,azureSurfaceView.unlitColorGain.rgb,vec4(vertexColorRgb,vertexColorAlpha),dot(worldNormal,viewDirection),coverage);
    baseColor=azureUnlitLayerSample(layerBase,p.rows[9].x)*p.rows[6];
    if(p.rows[11].y>.5)baseColor*=vec4(vertexColorRgb,vertexColorAlpha);
    return layered;
}
#endif

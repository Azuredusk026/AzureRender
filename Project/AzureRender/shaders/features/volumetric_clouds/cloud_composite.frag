#version 450
#extension GL_GOOGLE_include_directive : require
#include "cloud_view_ray.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 outColor;
layout(binding=0) uniform sampler2D cloudColor;
layout(binding=1) uniform sampler2D cloudDistance;
layout(binding=2) uniform sampler2D sceneDepth;
layout(push_constant) uniform View {mat4 inverseVP;vec4 eye;} p;
void main(){
    float depth=texture(sceneDepth,uv).r;
    CloudViewRay ray=cloudViewRay(p.inverseVP,p.eye.xyz,uv,depth);
    float limit=cloudSceneLimit(ray,depth);
    ivec2 size=textureSize(cloudColor,0);vec2 coord=uv*size-.5,f=fract(coord);
    float weights=0.;vec4 sum=vec4(0.);
    for(int y=0;y<2;y++)for(int x=0;x<2;x++){
        ivec2 pos=clamp(ivec2(floor(coord))+ivec2(x,y),ivec2(0),size-1);
        float prior=texelFetch(cloudDistance,pos,0).r;
        float w=(x==0?1.-f.x:f.x)*(y==0?1.-f.y:f.y)*exp(-abs(prior-limit)/max(2.,limit*.02));
        sum+=w*texelFetch(cloudColor,pos,0);weights+=w;
    }
    if(weights<.0001){outColor=vec4(0.);return;}
    sum/=weights;
    float opacity=1.-sum.a;
    if(opacity>.002 && opacity<.22){
        const ivec2 offsets[4]=ivec2[4](ivec2(-1,0),ivec2(1,0),ivec2(0,-1),ivec2(0,1));
        ivec2 center=ivec2(floor(coord+.5));
        vec4 filtered=sum;float total=1.;
        for(int i=0;i<4;i++){
            ivec2 pos=clamp(center+offsets[i],ivec2(0),size-1);
            vec4 neighbor=texelFetch(cloudColor,pos,0);
            float surface=texelFetch(cloudDistance,pos,0).r;
            float w=.16*exp(-abs(surface-limit)/max(2.,limit*.02))
                       *(1.-smoothstep(.10,.30,abs(neighbor.a-sum.a)));
            filtered+=w*neighbor;total+=w;
        }
        sum=mix(sum,filtered/total,1.-smoothstep(.07,.22,opacity));
    }
    outColor=vec4(sum.rgb,1.-sum.a);
}

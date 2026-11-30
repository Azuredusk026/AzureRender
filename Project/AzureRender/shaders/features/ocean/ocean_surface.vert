#version 450
#extension GL_GOOGLE_include_directive : require
#include "ocean_surface.glsl"
layout(binding=0) uniform sampler2DArray detailWaves;
layout(location=0) out vec3 position;
layout(location=1) out vec4 swellSlope;
layout(location=2) out vec2 domain;
const ivec2 corners[6]=ivec2[6](ivec2(0,0),ivec2(1,0),ivec2(0,1),ivec2(1,0),ivec2(1,1),ivec2(0,1));
void main(){
    int n=int(p.levels.z),cell=gl_VertexIndex/6;
    vec2 uv=vec2(ivec2(cell%n,cell/n)+corners[gl_VertexIndex%6])/float(n);
    vec2 ndc=(uv*2.-1.)*vec2(1.8,2.5);
    vec4 target=water.invViewProjection*vec4(ndc,1,1);
    vec3 ray=normalize(target.xyz/target.w-p.eye.xyz);
    float dy=p.eye.w-p.eye.y,d=ray.y*dy>0.?min(p.levels.w,dy/ray.y):p.levels.w;
    domain=p.eye.xz+ray.xz*d;
    WaveSurface g=WaveSurface(0,0,0,1,0,0,0,0,1);
    for(int i=0;i<6;i++)addGerstnerWave(water.waves[i],domain.x,domain.y,water.optics.w,g);
    float J=max(.08,g.dxx*g.dzz-g.dxz*g.dzx);
    vec3 shift=vec3(g.x,g.y,g.z);
    for(int i=0;i<int(p.levels.y);i++){
        float size=water.lengths[i];
        vec3 detail=textureLod(detailWaves,vec3(domain/size+.5/vec2(textureSize(detailWaves,0).xy),i),0).xyz;
        if(i==0)detail.y*=.22;
        shift+=cascadeWeight(i,d)*detail;
    }
    swellSlope=vec4((g.dxz*g.dyz-g.dzz*g.dyx)/J,(g.dzx*g.dyx-g.dxx*g.dyz)/J,1.-J,shift.y);
    position=vec3(domain.x,p.eye.w,domain.y)+shift;gl_Position=p.vp*vec4(position,1);
}

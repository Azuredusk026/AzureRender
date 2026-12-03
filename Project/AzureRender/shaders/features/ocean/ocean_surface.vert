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
    vec2 ndc=(uv*2.-1.)*vec2(1.22,1.38);
    vec4 target=water.invViewProjection*vec4(ndc,1,1);
    vec3 origin=p.eye.xyz,ray=normalize(target.xyz/target.w-origin);
    if(oceanOrthographicView()){
        vec4 nearPoint=water.invViewProjection*vec4(ndc,0.,1.);
        vec3 onNearPlane=nearPoint.xyz/nearPoint.w;
        ray=oceanParallelRay();
        origin=onNearPlane+ray*dot(p.eye.xyz-onNearPlane,ray);
    }
    float dy=p.eye.w-origin.y,d=ray.y*dy>0.?min(p.levels.w,dy/ray.y):p.levels.w;
    domain=origin.xz+ray.xz*d;
    WaveSurface g=WaveSurface(0,0,0,1,0,0,0,0,1);
    for(int i=0;i<6;i++)addGerstnerWave(water.waves[i],domain.x,domain.y,water.optics.w,g);
    float J=max(.08,g.dxx*g.dzz-g.dxz*g.dzx);
    vec3 shift=vec3(g.x,g.y,g.z);
    float compression=1.-J;
    for(int i=0;i<int(p.levels.y);i++){
        float size=water.lengths[i];
        vec4 detail=textureLod(detailWaves,vec3(domain/size+.5/vec2(textureSize(detailWaves,0).xy),i),0);
        float weight=cascadeWeight(i,d);
        shift+=weight*detail.xyz;
        compression+=weight*(1.-detail.w);
    }
    float geometryWeight=1.-smoothstep(180.,1400.,d);
    // Keep the outer guard vertices on the water plane so a nearby
    // displaced trough cannot pull the mesh boundary into the viewport.
    vec2 guard=smoothstep(vec2(1.),vec2(1.22,1.38),abs(ndc));
    geometryWeight*=1.-max(guard.x,guard.y);
    shift*=geometryWeight;
    swellSlope=vec4((g.dxz*g.dyz-g.dzz*g.dyx)/J,(g.dzx*g.dyx-g.dxx*g.dyz)/J,compression,shift.y);
    position=vec3(domain.x,p.eye.w,domain.y)+shift;gl_Position=p.vp*vec4(position,1);
}

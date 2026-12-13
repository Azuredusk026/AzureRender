#version 450
#extension GL_GOOGLE_include_directive : require
#include "ocean_surface.glsl"
#include "ocean_waterline.glsl"
#include "ocean_swash.glsl"
layout(binding=0) uniform sampler2DArray detailWaves;
layout(location=0) out vec3 position;
layout(location=1) out vec4 swellSlope;
layout(location=2) out vec2 domain;
layout(location=3) out vec4 swash;
const ivec2 corners[6]=ivec2[6](ivec2(0,0),ivec2(1,0),ivec2(0,1),ivec2(1,0),ivec2(1,1),ivec2(0,1));
void main(){
    int n=int(p.levels.z),cell=gl_VertexIndex/6;
    vec2 uv=vec2(ivec2(cell%n,cell/n)+corners[gl_VertexIndex%6])/float(n);
    vec2 ndc=(uv*2.-1.)*vec2(1.22,1.38);
    // Keep a full wave outside the viewport before constraining the
    // boundary. Without overscan, displaced guard vertices can project
    // back across the near field and stretch a thin strip into a wall.
    vec2 border = max(abs(ndc) - 1., vec2(0.)) / vec2(.22,.38);
    ndc += sign(ndc) * border * border * vec2(1.55, 3.2);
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
    vec2 guard=smoothstep(vec2(.84),vec2(1.),border);
    geometryWeight*=1.-max(guard.x,guard.y);
    bool sloping=water.bed.w>0.;
    swash=vec4(0.);
    if(sloping)swash=swashDisplacement(domain,shift,compression);
    shift*=geometryWeight;
    swellSlope=vec4((g.dxz*g.dyz-g.dzz*g.dyx)/J,(g.dzx*g.dyx-g.dxx*g.dyz)/J,compression,shift.y);
    swellSlope.xy*=1.-swash.x;
    position=vec3(domain.x,p.eye.w,domain.y)+shift;
    gl_Position=p.vp*vec4(position,1);
    if (swash.x < .01 && d < 24. && water.foam.w > 0. && gl_Position.w > 0.) {
        vec3 screen = gl_Position.xyz / gl_Position.w;
        if (all(lessThan(abs(screen.xy), vec2(1.)))) {
            ivec2 pixel = ivec2((screen.xy * .5 + .5) * water.wind.zw);
            pixel = min(pixel, imageSize(opaqueDepth) - 1);
            vec3 contact = waterline(pixel, screen.z, position, -ray, domain,
                                     shift.y/max(2., water.optics.z), compression);
            float lip = contact.z * contact.y * contact.x * (1. - contact.x) * 4.;
            // A single covered vertex on a silhouette cannot support a wave.
            // Fade when either adjacent grid column misses the solid.
            if (lip > 0.) {
                ivec2 stepX = ivec2(ceil(1.22 * water.wind.z / float(n)), 0);
                ivec2 left = max(pixel - stepX, ivec2(0));
                ivec2 right = min(pixel + stepX, imageSize(opaqueDepth) - 1);
                vec3 a = opaqueHit(left, imageLoad(opaqueDepth, left).r);
                vec3 b = opaqueHit(right, imageLoad(opaqueDepth, right).r);
                lip *= 1. - smoothstep(.18, .40, length(a - b));
            }
            float rise = min(.11, .065 * water.optics.z) * lip
                       * (1. - smoothstep(12., 24., d)) * min(water.foam.w, 1.);
            position.y += rise;
            swellSlope.w += rise;
            swellSlope.z += 3. * rise;
            gl_Position = p.vp * vec4(position, 1.);
        }
    }
}

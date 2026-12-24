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
void main(){
    int n = int(p.levels.z);
    int stride = n + 1;
    vec2 uv = vec2(ivec2(gl_VertexIndex % stride, gl_VertexIndex / stride)) / float(n);
#ifdef AZURE_OCEAN_INTERFACE
    // Projection onto a plane degenerates at zero eye height. A concentric
    // world chart keeps triangles on both sides of the near plane, including
    // when the eye is in a trough and the entire visible crest is above it.
    vec2 q = 2. * uv - 1.;
    float r = max(abs(q.x),abs(q.y));
    float scale = 4.5 + 22.*r*r + 130.*pow(r,6.) + max(0.,p.levels.w-156.5)*pow(r,24.);
    domain = p.eye.xz + q*scale;
    vec3 relative = vec3(domain.x,p.eye.w,domain.y) - p.eye.xyz;
    float d = length(relative);
    vec3 ray = oceanOrthographicView() ? oceanParallelRay() : relative/max(.0001,d);
    vec2 border = vec2(smoothstep(.92,1.,r));
#else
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
#endif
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
    shoreFoam=vec4(0.);
    shoreSlope=vec2(0.);
    if(sloping)swash=swashDisplacement(domain,shift,compression);
    shift*=geometryWeight;
    swellSlope=vec4((g.dxz*g.dyz-g.dzz*g.dyx)/J,(g.dzx*g.dyx-g.dxx*g.dyz)/J,compression,shift.y);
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

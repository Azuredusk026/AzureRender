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
layout(location=6) out vec2 orbitalVelocity;

// Estimate horizontal particle motion using the two sides of a crest.
// The open-water FFT uses positive spatial and temporal phase. A chart
// translation along the wind therefore advances time. An eighth of the
// representative wavelength places the two taps a quarter cycle apart.
vec2 bandVelocity(vec2 uv,int layer,float size) {
    float modes = layer+1==int(p.levels.y) ? 4. : 6.;
    vec2 offset = water.wind.xy/(8.*modes);
    vec2 a = textureLod(detailWaves,vec3(uv-offset,layer),0.).xz;
    vec2 b = textureLod(detailWaves,vec3(uv+offset,layer),0.).xz;
    float frequency = sqrt(9.81*6.2831853*modes/size);
    return (b-a)*(.70710678*frequency);
}

void main(){
    int n = int(p.levels.z);
    int stride = n + 1;
    vec2 uv = vec2(ivec2(gl_VertexIndex % stride, gl_VertexIndex / stride)) / float(n);
#ifdef AZURE_OCEAN_INTERFACE
    // A monotonic, view-aligned grid retains rear coverage at a crest.
    // No projection here divides by the eye's height over the waves.
    vec2 q = 2.*uv-1.;
    float r = max(abs(q.x),abs(q.y));
    vec4 centre = water.invViewProjection*vec4(0.,0.,.5,1.);
    vec3 forward = normalize(centre.xyz-centre.w*p.eye.xyz);
    float horizontal = length(forward.xz);
    vec2 side = water.invViewProjection[0].xz;
    if (oceanOrthographicView() || dot(side,side)<1e-8) {
        float scale = 4.5 + 22.*r*r + 130.*pow(r,6.) + max(0.,p.levels.w-156.5)*pow(r,24.);
        domain = p.eye.xz+q*scale;
    } else {
        vec2 axis = normalize(vec2(side.y,-side.x));
        // Keep the forward step close to the cross-track spacing over
        // the first ten metres. A rational tail reaches the far plane.
        float centreRow = .5-.355*smoothstep(.36,.91,horizontal);
        float y = uv.y-centreRow;
        float u = abs(y)/(y>=0. ? 1.-centreRow : centreRow);
        float tail = u*u*u / (1.-u+sqrt(2./max(1.,p.levels.w-19.)));
        float z = u*(10.+9.*u) + 2.*tail*tail;
        // Match derivatives at the eye even with fewer rows to the rear.
        if (y<0.) z *= mix(centreRow/(1.-centreRow),1.,smoothstep(0.,.55,u));
        float halfWidth = 1.55+1.25*length(water.invViewProjection[0].xyz)*length(vec2(z,p.eye.y-p.eye.w));
        float x = q.x*(halfWidth+p.levels.w*pow(abs(q.x),56.));
        domain = p.eye.xz + sign(y)*z*axis + x*vec2(axis.y,-axis.x);
        r = max(abs(q.x),u);
    }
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
    orbitalVelocity = vec2(0.);
    bool trackMotion = water.shore.x<=0. && water.foam.w>0. && d<28.;
    for (int i=0;i<6;i++) {
        GerstnerWave wave = water.waves[i];
        float h = g.y;
        addGerstnerWave(wave,domain.x,domain.y,water.optics.w,g);
        // Derivative of horizontal*cos(phase), reusing the vertical sine.
        float speed = (g.y-h)*wave.omega*wave.horizontal/max(1e-6,wave.amplitude);
        orbitalVelocity += speed*vec2(wave.dx,wave.dz);
    }
    float J=max(.08,g.dxx*g.dzz-g.dxz*g.dzx);
    vec3 shift=vec3(g.x,g.y,g.z);
    float compression=1.-J;
    for(int i=0;i<int(p.levels.y);i++){
        float size=water.lengths[i];
        vec2 st = domain/size+.5/vec2(textureSize(detailWaves,0).xy);
        vec4 detail=textureLod(detailWaves,vec3(st,i),0);
        if (trackMotion) orbitalVelocity += bandVelocity(st,i,size);
        float weight=cascadeWeight(i,d);
        shift+=weight*detail.xyz;
        compression+=weight*(1.-detail.w);
    }
    orbitalVelocity *= 1.-smoothstep(18.,28.,d);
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
    // A single visible layer cannot support a displaced cap at an
    // offshore silhouette. Only displace run-up on a shallow shoreline.
    if (water.shore.x > 0. && swash.x < .01 && d < 24. && water.foam.w > 0. && gl_Position.w > 0.) {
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

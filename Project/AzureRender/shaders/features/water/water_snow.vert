#version 450
#extension GL_GOOGLE_include_directive : require
#include "medium.glsl"
layout(location=0) out vec2 disc;
layout(location=1) flat out vec3 world;
layout(location=2) flat out float energy;
layout(location=3) flat out float distanceM;

// One candidate per half-metre world cell. The moving chart only selects
// cells in view range. No random variable is keyed to a pixel or frame.
uint mixBits(uint v) {
    v ^= v>>16;
    v *= 0x7feb352du;
    v ^= v>>15;
    v *= 0x846ca68bu;
    return v^(v>>16);
}
float uniformValue(uint seed) { return float(mixBits(seed)>>8)*(1./16777216.); }

void main() {
    uint id = uint(gl_VertexIndex)/3u;
    ivec3 offset = ivec3(id%40u,(id/40u)%40u,id/1600u)-20;
    float t = medium.grid.y;
    vec3 drift = t*medium.particles.xyz;
    ivec3 cell = ivec3(floor((medium.eye.xyz-drift)*2.))+offset;
    uint seed = mixBits(uint(cell.x)*73856093u^uint(cell.y)*19349663u^uint(cell.z)*83492791u);
    gl_Position = vec4(0.,0.,-1.,1.);
    if (uniformValue(seed)*8.>=medium.particles.w) return;
    vec3 jitter = vec3(uniformValue(seed+1u),uniformValue(seed+2u),uniformValue(seed+3u));
    vec3 anchor = (vec3(cell)+jitter)*.5;
    float phase = 6.283185*uniformValue(seed+4u);
    vec3 sway = vec3(.10*sin(anchor.z*1.53+.87*t+phase),
                     .038*sin(anchor.x+1.19*t+phase),
                     .062*cos(anchor.y*.73+.67*t+phase));
    world = anchor+drift+sway;
    vec4 clip = medium.viewProjection*vec4(world,1.);
    if (clip.w<=0. || clip.z<0. || clip.z>clip.w || any(greaterThan(abs(clip.xy),vec2(clip.w*1.1)))) return;
    vec3 origin,dir;
    viewRay(clip.xy/clip.w*.5+.5,origin,dir);
    distanceM = dot(world-origin,dir);
    if (distanceM<.32 || distanceM>9.) return;
    float relativeSize = uniformValue(seed+5u);
    float radius = mix(.0015,.008,relativeSize*relativeSize);
    // Unit disc covered by a single triangle. Convert metres to clip
    // offsets using the orthonormal camera's two projected row lengths.
    vec2 pixel = 2./medium.viewport.xy;
    mat4 rows = transpose(medium.viewProjection);
    vec2 projected = radius*vec2(length(rows[0].xyz),length(rows[1].xyz));
    float blur = 1.12+min(3.,medium.lens.y*abs(1.-medium.lens.z/distanceM));
    vec2 footprint = max(projected,blur*pixel*clip.w);
    float coverage = min(1.,projected.x*projected.y/(footprint.x*footprint.y));
    energy = sqrt(coverage)*(.3+.7*uniformValue(seed+6u));
    energy *= smoothstep(.32,.85,distanceM)*(1.-smoothstep(6.,9.,distanceM));
    const vec2 corners[3] = vec2[3](vec2(-1.732,-1.),vec2(1.732,-1.),vec2(0.,2.));
    disc = corners[gl_VertexIndex%3];
    gl_Position = clip+vec4(disc*footprint,0.,0.);
}

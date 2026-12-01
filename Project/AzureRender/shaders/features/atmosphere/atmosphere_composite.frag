#version 450
#extension GL_GOOGLE_include_directive : require
#include "sky_coordinates.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(binding=0) uniform sampler2D skyView;
layout(binding=1) uniform sampler3D aerial;
layout(binding=2) uniform sampler2D sceneDepth;
layout(push_constant) uniform View { mat4 inverseViewProjection; vec4 observer,sun,solar; } p;
const float pi=3.14159265359;
void main() {
    float depth=texture(sceneDepth,uv).r;
    vec4 world=p.inverseViewProjection*vec4(uv*2.-1.,depth,1.);
    vec3 offset=world.xyz/world.w-p.observer.xyz;
    vec3 dir=normalize(offset);
    vec2 sky=skyUV(dir);
    if(depth>=.999999){
        vec3 sun=normalize(p.sun.xyz);
        float angle=atan(length(cross(dir,sun)),dot(dir,sun));
        float aa=max(.00008,.5*fwidth(angle));
        float radius=p.observer.w;
        float disk=1.-smoothstep(radius-max(aa,.001),radius+aa,angle);
        float halo=exp(-max(0.,angle-radius)/.0075);
        float g=clamp(p.sun.w+.12,0.,.96);
        float mie=(1.-g*g)/(4.*pi*pow(1.+g*g-2.*g*clamp(dot(dir,sun),-1.,1.),1.5));
        vec3 sunlight=p.solar.rgb*(7.2*disk+.38*halo+p.solar.w*mie)*smoothstep(-.01,.01,sun.y);
        color=vec4(texture(skyView,sky).rgb+sunlight,1.);
    }
    else {
        float slice=log2(1.+length(offset))/16.;
        vec4 medium=texture(aerial,vec3(sky,clamp(slice-.5/float(textureSize(aerial,0).z),0.,1.)));
        color=vec4(medium.rgb,1.-medium.a);
    }
}

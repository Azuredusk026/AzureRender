#version 450
#extension GL_GOOGLE_include_directive : require
#include "sky_coordinates.glsl"
#include "ambient_response.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(binding=0) uniform sampler2D skyView;
layout(binding=1) uniform sampler3D aerial;
layout(binding=2) uniform sampler2D sceneDepth;
layout(push_constant) uniform View { mat4 inverseViewProjection; vec4 observer,sun,solar,shell; } p;
layout(binding=3) uniform sampler2D opticalTable;
#include "sampled_transmittance.glsl"
#include "celestial.glsl"
layout(binding=4) uniform sampler2D cloudTransmittance;
#include "solar_diffraction.glsl"
const float pi=3.14159265359;
void main() {
    if(p.shell.w>.5){
        color=vec4(solarDiffraction(uv,p.observer),0.);
        return;
    }
    float depth=texture(sceneDepth,uv).r;
    vec4 world=p.inverseViewProjection*vec4(uv*2.-1.,depth,1.);
    vec3 offset=world.xyz/world.w-p.observer.xyz;
    vec3 dir=normalize(offset);
    if(abs(p.inverseViewProjection[2].w)<1e-7) dir=normalize(p.inverseViewProjection[2].xyz/p.inverseViewProjection[3].w);
    vec2 sky=skyUV(dir);
    if(depth>=.999999){
        vec3 sun=normalize(p.sun.xyz);
        float angle=atan(length(cross(dir,sun)),dot(dir,sun));
        float aa=max(.00008,.5*fwidth(angle));
        float radius=max(.0005,p.observer.w);
        float edge=max(aa*2.5,radius*.28);
        float mu=sqrt(clamp(1.-pow(angle/max(radius+edge*.5,1e-5),2.),0.,1.));
        float limb=mix(.58,1.,pow(mu,.45));
        float disk=(1.-smoothstep(radius-edge*.65,radius+edge,angle))*limb;
        float corona=exp(-max(0.,angle-radius*.75)/max(radius*.95,.0045));
        float halo=exp(-max(0.,angle-radius)/.022);
        float g=clamp(p.sun.w+.12,0.,.96);
        float mie=(1.-g*g)/(4.*pi*pow(1.+g*g-2.*g*clamp(dot(dir,sun),-1.,1.),1.5));
        vec3 direct=sampleAtmosphereTransmittance(opticalTable,p.shell.xy,p.shell.z,sun.y)*p.solar.rgb;
        // The limb can remain visible while the centre has already set.
        if (disk>0. && sun.y<radius*2.)
            direct=sampleAtmosphereTransmittance(opticalTable,p.shell.xy,p.shell.z,dir.y)*p.solar.rgb;
        // The perspective disk is resolved with same-frame cloud transmission.
        // Orthographic cameras have no finite focal point on the sensor.
        float parallelDisk=abs(p.inverseViewProjection[2].w)<1e-7 ? 14.*disk : 0.;
        vec3 sunlight=direct*(parallelDisk+.24*corona+.18*halo+.75*p.solar.w*mie);
        vec3 night=celestialRadiance(dir,sun,aa);
        color=vec4(texture(skyView,sky).rgb+sunlight+night,1.);
    }
    else {
        float slice=log2(1.+length(offset))/16.;
        vec4 medium=texture(aerial,vec3(sky,clamp(slice-.5/float(textureSize(aerial,0).z),0.,1.)));
        // Already shaded geometry carries its own direct and emissive lighting.
        float optical=medium.a/ambientDaylight(p.solar.rgb,p.sun.y);
        color=vec4(medium.rgb,1.-clamp(optical,0.,1.));
    }
}

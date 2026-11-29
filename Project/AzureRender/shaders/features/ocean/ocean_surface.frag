#version 450
#extension GL_GOOGLE_include_directive : require
#include "ocean_surface.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec4 swellSlope;
layout(location=2) in vec2 domain;
layout(location=0) out vec4 color;
layout(binding=1) uniform sampler2DArray normalsFoam;
layout(binding=2) uniform sampler2D skyView;
layout(binding=3) uniform sampler2D cloudShadow;
layout(binding=5) uniform sampler3D aerial;
const float pi=3.14159265359;
vec2 skyUV(vec3 v){return vec2(atan(v.z,v.x)/(2.*pi)+.5,asin(clamp(v.y,-1.,1.))/pi+.5);}
float cloudVisibility(vec2 xz){
    float span=max(1.,p.light.w),texel=span/128.;
    vec2 uv=(xz-floor(p.eye.xz/texel)*texel)/span+.5;
    return p.light.w>.5?mix(1.,texture(cloudShadow,clamp(uv,0.,1.)).r,
        1.-smoothstep(.43,.50,max(abs(uv.x-.5),abs(uv.y-.5)))):1.;
}
void main(){
    float distanceMeters=length(p.eye.xyz-position);
    vec2 slope=swellSlope.xy;float foam=0.;
    for(int i=0;i<int(p.levels.y);i++){
        float size=p.levels.x*exp2(2.*float(i)),weight=cascadeWeight(i,distanceMeters);
        vec4 nf=texture(normalsFoam,vec3(domain/size+.5/vec2(textureSize(normalsFoam,0).xy),i));
        slope+=weight*nf.xz/max(.08,nf.y);foam=max(foam,weight*nf.w);
    }
    float crest=clamp(swellSlope.w/max(.1,water.optics.z)+2.*swellSlope.z,0.,1.);
    foam=max(foam,smoothstep(.11,.27,swellSlope.z)*crest);
    vec3 N=normalize(vec3(slope.x,1,slope.y)),V=normalize(p.eye.xyz-position),L=normalize(p.sun.xyz);
    vec3 R=reflect(-V,N);R.y=max(.005,R.y);R=normalize(R);
    vec3 sky=p.sun.w>.5?texture(skyView,skyUV(R)).rgb:mix(vec3(.22,.42,.55),vec3(.08,.23,.45),R.y);
    float cloudHeight=water.cloud.x,reflectionCoverage=1.-cloudVisibility(position.xz+
        (R.xz/max(.08,R.y)-L.xz/max(.12,L.y))*cloudHeight);
    sky=mix(sky,vec3(.65,.75,.82)*(.55+.45*max(0.,L.y)),reflectionCoverage*.7);
    float NV=max(.015,dot(N,V)),NL=max(0.,dot(N,L)),visibility=cloudVisibility(position.xz);
    float F=.0204+.9796*pow(1.-NV,5.);
    vec3 H=normalize(V+L);float NH=max(0.,dot(N,H)),a2=.0018;
    float D=a2/(pi*pow(NH*NH*(a2-1.)+1.,2.));
    float glint=min(8.,D*.0204*NL/(4.*max(.1,NV)*max(.1,NL)))*visibility;
    // Finite geophysical water depth and the refracted viewing angle determine the optical path.
    vec3 refracted=refract(-V,N,1./1.333);
    float path=max(0.,water.optics.y+position.y-p.eye.w)/max(.12,-refracted.y);
    vec3 transmittance=exp(log(clamp(water.tint.rgb,.001,.999))*path/water.optics.x);
    vec3 body=water.scattering.rgb*(1.-transmittance)*(.14+.42*NL*visibility)*water.subsurface.w;
    vec3 transmitted=vec3(.035,.11,.09)*transmittance;
    float backlit=pow(max(0.,dot(-V,L)),3.);
    float thin=clamp(water.subsurface.x*crest+water.subsurface.y*max(0.,swellSlope.z),0.,1.);
    vec3 subsurface=water.tint.rgb*p.light.rgb*.15*visibility*backlit*thin*water.subsurface.z;
    vec3 radiance=mix(transmitted+body+subsurface,sky,F)+glint*p.light.rgb;
    radiance=mix(radiance,vec3(.76,.82,.83)*(.38+.62*NL*visibility),clamp(foam,0.,1.));
    if(p.sun.w>.5){
        vec2 uv=skyUV(-V);vec4 air=texture(aerial,vec3(uv,clamp(log2(1.+distanceMeters)/16.,0.,1.)));
        radiance=radiance*air.a+air.rgb;
        float layer=1.-smoothstep(water.fog.x,water.fog.y,.5*(p.eye.y+position.y));
        float haze=1.-exp(-layer*distanceMeters/max(1.,water.fog.z));
        vec3 horizon=texture(skyView,skyUV(normalize(vec3(-V.x,.012,-V.z)))).rgb;
        radiance=mix(radiance,horizon*water.cloud.yzw,haze*(.65+.35*max(0.,dot(-V,L))*water.fog.w));
    }
    color=vec4(radiance,1.);
}

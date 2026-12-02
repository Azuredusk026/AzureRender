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
layout(binding=6) uniform sampler2D opaqueDepth;
layout(binding=7) uniform sampler2D priorClouds;
layout(binding=8) uniform sampler2D atmosphereTransmittance;
const float pi=3.14159265359;
#include "features/atmosphere/sky_coordinates.glsl"
#include "features/atmosphere/transmittance_coordinates.glsl"

vec3 surfaceSunlight(float altitude, float sunCosine) {
    if (p.sun.w < .5)
        return p.light.rgb * mix(vec3(1.,.63,.33), vec3(1.,.98,.91), smoothstep(.15,.78,sunCosine));

    vec2 shell = water.planetRadiusAndHeight;
    float h = clamp(altitude, 0., shell.y);
    if (atmosphereGroundHit(shell.x, h, sunCosine)) return vec3(0.);
    ivec2 last = textureSize(atmosphereTransmittance, 0) - 1;
    vec2 pixel = atmosphereTransmittanceUV(shell, h, sunCosine) * vec2(last);
    ivec2 lo = ivec2(pixel), hi = min(lo + 1, last);
    vec2 f = fract(pixel);
    vec3 lower = mix(texelFetch(atmosphereTransmittance, lo, 0).rgb,
                     texelFetch(atmosphereTransmittance, ivec2(hi.x, lo.y), 0).rgb, f.x);
    vec3 upper = mix(texelFetch(atmosphereTransmittance, ivec2(lo.x, hi.y), 0).rgb,
                     texelFetch(atmosphereTransmittance, hi, 0).rgb, f.x);
    return p.light.rgb * mix(lower, upper, f.y);
}

float cloudVisibility(vec2 xz){
    float span=max(1.,p.light.w),texel=span/128.;
    vec2 uv=(xz-floor(p.eye.xz/texel)*texel)/span+.5;
    return p.light.w>.5?mix(1.,texture(cloudShadow,clamp(uv,0.,1.)).r,
        1.-smoothstep(.43,.50,max(abs(uv.x-.5),abs(uv.y-.5)))):1.;
}
vec2 cellPoint(vec2 cell){
    vec3 h=fract(cell.xyx*vec3(.1031,.1030,.0973));
    h+=dot(h,h.yzx+33.33);
    return fract((h.xx+h.yz)*h.zy);
}
// Soft voids around bubble centres leave rounded patches of foam.
float bubbleCoverage(vec2 q,float width) {
    vec2 cell=floor(q),local=fract(q);
    float nearest=4.;
    for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
        vec2 offset=vec2(x,y),d=offset+.18+.64*cellPoint(cell+offset)-local;
        nearest=min(nearest,dot(d,d));
    }
    return smoothstep(.045-width,.16+width,nearest);
}
float valueNoise(vec2 q){
    vec2 i=floor(q),f=fract(q);f=f*f*(3.-2.*f);
    return mix(mix(cellPoint(i).x,cellPoint(i+vec2(1,0)).x,f.x),
               mix(cellPoint(i+vec2(0,1)).x,cellPoint(i+1.).x,f.x),f.y);
}
float foamNoise(vec2 q){
    return .55*valueNoise(q)+.30*valueNoise(2.13*q+3.2)+.15*valueNoise(4.57*q-6.7);
}
// RGB holds the white core, submerged bubble halo and advected residual foam.
vec3 foamLayers(float breaking,float history,float footprint){
    vec2 wind=water.wind.xy,across=vec2(-wind.y,wind.x);
    vec2 q=vec2(dot(domain,wind)-water.optics.w*.32,dot(domain,across))*vec2(1.4,3.2);
    float resolved=1.-smoothstep(.07,.38,footprint);
    float noise=.5,pores=.68;
    if(resolved>0. && max(breaking,history)>.012){
        q+=.8*vec2(valueNoise(q*.30),valueNoise(q*.30+8.));
        noise=mix(.5,foamNoise(q),resolved);
        pores=mix(.68,bubbleCoverage(q*2.3,clamp(footprint*.5,.005,.09)),resolved);
    }
    float edge=(noise-.50)*.22;
    float core=smoothstep(.07,.38,breaking+edge)*mix(.72,1.,pores);
    float halo=smoothstep(.025,.22,max(breaking,history*.45)+edge*.4);
    float trail=smoothstep(.025,.31,history+edge*.6)*pores*mix(.36,.74,noise);
    return vec3(core,halo,trail);
}
vec2 microSlope(vec2 pos,float footprint){
    vec2 along=water.wind.xy,across=vec2(-along.y,along.x),q=vec2(dot(pos,along),dot(pos,across));
    const vec2 dirs[3]=vec2[3](vec2(.89,.456),vec2(.96,-.280),vec2(.71,.704));
    const float periods[3]=float[3](.42,.23,.12);
    const float amps[3]=float[3](.0055,.0045,.0035);
    vec2 slope=vec2(0.);
    for(int i=0;i<3;++i){
        float k=2.*pi/periods[i],gain=1.-smoothstep(.12,.40,footprint/periods[i]);
        float phase=k*dot(q,dirs[i])-sqrt(9.81*k)*water.optics.w+.45*sin(.65*q.y+.28*q.x);
        slope+=dirs[i]*amps[i]*gain*cos(phase);
    }
    return along*slope.x+across*slope.y;
}
float ggxSun(float nh,float nv,float nl,float vh,float roughness){
    float a2=pow(roughness,4.);
    float d=(1.-nh*nh)+nh*nh*a2;
    float distribution=a2/(pi*d*d+1e-12);
    float smith=.5/max(.0001,nl*sqrt(nv*nv*(1.-a2)+a2)+nv*sqrt(nl*nl*(1.-a2)+a2));
    return distribution*smith*nl*(.0204+.9796*pow(1.-vh,5.));
}
vec3 opaquePosition(vec2 uv,float depth){
    vec4 h=water.invViewProjection*vec4(uv*2.-1.,depth,1.);
    return h.xyz/h.w;
}
float contactAndPath(float distanceMeters,inout float path,float footprint){
    vec2 size=vec2(textureSize(opaqueDepth,0)),uv=gl_FragCoord.xy/water.wind.zw;
    float radius=clamp(.24*size.y/max(distanceMeters,1.),1.,10.);
    float coverage=0.;
    const vec2 offsets[5]=vec2[5](vec2(0),vec2(1,0),vec2(-1,0),vec2(0,1),vec2(0,-1));
    for(int i=0;i<5;i++){
        vec2 sampleUV=(floor((uv+offsets[i]*radius/size)*size)+.5)/size;
        float z=textureLod(opaqueDepth,sampleUV,0.).r;
        if(z>=.999999)continue;
        vec3 delta=opaquePosition(sampleUV,z)-position;
        coverage=max(coverage,(1.-smoothstep(.04,.34,length(delta.xz)))*(1.-smoothstep(.06,.34,abs(delta.y))));
        if(i==0 && delta.y<0.)path=min(path,length(delta));
    }
    if(coverage>0.){
        vec2 drift=water.wind.xy*water.optics.w*.28;
        vec2 cq=(domain-drift)*3.2;
        float n=foamNoise(cq);
        float fine=foamNoise(cq*2.4+vec2(5.3,-3.1));
        float pores=bubbleCoverage(cq*2.8,clamp(footprint*.6,.008,.10));
        float erode=smoothstep(.26,.76,n*.65+fine*.35);
        coverage=smoothstep(.18,.88,coverage*erode)*mix(.35,1.,pores);
    }
    return coverage;
}
void main(){
    float distanceMeters=length(p.eye.xyz-position);
    float footprint=max(length(dFdx(domain)),length(dFdy(domain)));
    vec2 slope=swellSlope.xy;
    float foam=0.,unresolvedVariance=0.;
    const vec4 foamWeights=vec4(.55,1.,.94,.72);
    vec2 normalSize=vec2(textureSize(normalsFoam,0).xy);
    for(int i=0;i<int(p.levels.y);i++){
        float size=water.lengths[i],weight=cascadeWeight(i,distanceMeters);
        vec2 uv=domain/size+.5/normalSize;
        vec4 nf=texture(normalsFoam,vec3(uv,i));
        float normalLen=clamp(length(nf.xyz),.01,1.);
        float toksvigVar=clamp((1.-normalLen)/normalLen,0.,1.);
        unresolvedVariance+=weight*weight*toksvigVar;
        slope+=weight*nf.xz/max(.12,nf.y);
        foam=max(foam,foamWeights[i]*weight*nf.w);
    }
    if(distanceMeters<10.)slope+=microSlope(domain,footprint)*(1.-smoothstep(2.5,10.,distanceMeters));
    vec3 N=normalize(vec3(slope.x,1,slope.y)),V=normalize(p.eye.xyz-position),L=normalize(p.sun.xyz);
    float visibility=cloudVisibility(position.xz);
    float nv=clamp(dot(N,V),.018,1.),nl=max(0.,dot(N,L));
    vec3 H=normalize(V+L);
    float nh=clamp(dot(N,H),0.,1.),vh=max(0.,dot(V,H));
    float pixelVariance=.06*(dot(dFdx(N),dFdx(N))+dot(dFdy(N),dFdy(N)));
    float totalVar=pixelVariance+unresolvedVariance;
    float sharpBase=water.tint.w*(.018/.14);
    float wideBase=water.tint.w*(.095/.14);
    float sharp=sqrt(clamp(sharpBase*sharpBase+.35*totalVar,sharpBase*sharpBase,max(sharpBase*sharpBase,.30*.30)));
    float wide=sqrt(clamp(wideBase*wideBase+.60*totalVar,wideBase*wideBase,max(wideBase*wideBase,.50*.50)));
    vec3 R=reflect(-V,N);
    float horizonWidth=clamp(fwidth(R.y),.035,.18);
    float skyVisibility=smoothstep(-horizonWidth,horizonWidth,R.y);
    R.y=max(.006,R.y);R=normalize(R);
    vec3 sky=p.sun.w>.5?texture(skyView,skyUV(R)).rgb:mix(vec3(.14,.24,.34),vec3(.07,.18,.37),R.y);
    vec3 cloudPoint=position+R*(max(1.,water.cloud.x-position.y)/R.y);
    float cloud=1.-cloudVisibility(cloudPoint.xz-L.xz/max(.12,L.y)*water.cloud.x);
    sky=mix(sky,vec3(.28,.32,.38),cloud*.62);
    if(water.history.x>.5){
        vec4 clip=water.cloudVP*vec4(cloudPoint,1.);
        vec2 uv=clip.xy/max(.001,clip.w)*.5+.5;
        float edge=min(min(uv.x,uv.y),min(1.-uv.x,1.-uv.y));
        vec4 prior=textureLod(priorClouds,clamp(uv,0.,1.),0.);
        if(clip.w>0.)sky=mix(sky,sky*prior.a+prior.rgb,.72*smoothstep(0.,.12,edge));
    }
    float fresnel=.0204+.9796*pow(1.-nv,5.);
    float glint=.82*ggxSun(nh,nv,nl,vh,sharp)+.18*ggxSun(nh,nv,nl,vh,wide);
    vec3 sunlight=surfaceSunlight(position.y,L.y);
    float path=max(0.,water.optics.y+position.y-p.eye.w)/max(.12,-refract(-V,N,1./1.333).y);
    float contact=contactAndPath(distanceMeters,path,footprint);
    vec3 transmittance=exp(log(clamp(water.tint.rgb,.001,.995))*path/max(.01,water.optics.x));
    vec3 skylight=p.sun.w>.5?texture(skyView,skyUV(vec3(0.,1.,0.))).rgb:vec3(.22,.30,.42);
    vec3 diffuseSky=vec3(.28,.40,.51)+1.5*skylight;
    vec3 body=water.scattering.rgb*(1.-transmittance)*(diffuseSky+.62*nl*visibility)*water.subsurface.w;
    body+=vec3(.008,.019,.029)*transmittance;
    float heightNorm=swellSlope.w/max(2.,water.optics.z);
    float crestPinch=smoothstep(.08,.55,swellSlope.z);
    float ridge=smoothstep(.28,.90,heightNorm)*(.35+.65*crestPinch);
    float crest=ridge*water.subsurface.y;
    float back=pow(max(0.,dot(V,-normalize(L+N*.35))),4.)+.14*pow(max(0.,dot(V,-L)),2.);
    vec3 transmitted=sunlight*vec3(.02,.40,.44)*back*crest*visibility
                    *water.subsurface.x*water.subsurface.z;
    float trough=(1.-smoothstep(-.36,.05,heightNorm))*(1.-smoothstep(.03,.36,nl));
    sky*=skyVisibility*water.scattering.w*(1.-.24*trough*(1.-nv));
    vec3 radiance=mix(body,sky,fresnel)+transmitted*(1.-fresnel)+sunlight*min(glint,28.)*visibility;
    float breaker=foam*smoothstep(.03,.35,swellSlope.z);
    vec3 layers=foamLayers(max(breaker,contact*.46),max(foam,contact*.62),footprint);
    vec3 foamLight=vec3(.87,.91,.92)*(vec3(.13)+.65*skylight+sunlight*(.16+.84*nl)*visibility/pi);
    radiance=mix(radiance,foamLight*vec3(.21,.64,.66),.40*layers.y);
    radiance=mix(radiance,foamLight*.83,layers.z);
    radiance=mix(radiance,foamLight,layers.x);
    if(p.sun.w>.5){
        vec2 uv=skyUV(-V);vec4 air=texture(aerial,vec3(uv,clamp(log2(1.+distanceMeters)/16.,0.,1.)));
        radiance=radiance*air.a+air.rgb;
        float layer=1.-smoothstep(water.fog.x,water.fog.y,.5*(p.eye.y+position.y));
        float haze=1.-exp(-layer*distanceMeters/max(1.,water.fog.z));
        vec3 horizon=texture(skyView,skyUV(normalize(vec3(-V.x,.002,-V.z)))).rgb;
        radiance=mix(radiance,horizon*water.cloud.yzw,haze*.56);
        radiance=mix(radiance,texture(skyView,uv).rgb,smoothstep(.58,.98,distanceMeters/p.levels.w));
    }
    color=vec4(radiance,1.);
}

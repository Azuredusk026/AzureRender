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
#include "features/atmosphere/sampled_transmittance.glsl"

vec3 surfaceSunlight(float altitude, float sunCosine) {
    if (p.sun.w < .5)
        return p.light.rgb * mix(vec3(1.,.63,.33), vec3(1.,.98,.91), smoothstep(.15,.78,sunCosine));

    return p.light.rgb * sampleAtmosphereTransmittance(atmosphereTransmittance,water.planetRadiusAndHeight,altitude,sunCosine);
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
// Returns x = rounded bubble-void pores, y = honeycomb lace filaments (F2 - F1).
vec2 foamCells(vec2 q,float width) {
    vec2 cell=floor(q),local=fract(q);
    float d1=4.,d2=4.;
    for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
        vec2 offset=vec2(x,y),d=offset+.18+.64*cellPoint(cell+offset)-local;
        float dist2=dot(d,d);
        if(dist2<d1){d2=d1;d1=dist2;}
        else if(dist2<d2){d2=dist2;}
    }
    float pores=smoothstep(.045-width,.17+width,d1);
    float edge=sqrt(d2)-sqrt(d1);
    float lace=1.-smoothstep(.035+width*.45,.23+width*1.5,edge);
    return vec2(pores,lace);
}
float valueNoise(vec2 q){
    vec2 i=floor(q),f=fract(q);f=f*f*(3.-2.*f);
    return mix(mix(cellPoint(i).x,cellPoint(i+vec2(1,0)).x,f.x),
               mix(cellPoint(i+vec2(0,1)).x,cellPoint(i+1.).x,f.x),f.y);
}
float foamNoise(vec2 q){
    return .55*valueNoise(q)+.30*valueNoise(2.13*q+3.2)+.15*valueNoise(4.57*q-6.7);
}
// RGB holds aerated whitecore, submerged bubble halo, and wind-dragged honeycomb lace trail.
vec3 foamLayers(float breaking,float history,float contactInner,float footprint){
    float signal=max(max(breaking,history),contactInner);
    if(signal<=.025)return vec3(0.);
    vec2 wind=water.wind.xy,across=vec2(-wind.y,wind.x);
    float laceScale=max(.25,water.foam.z);
    vec2 windCoord=vec2(dot(domain,wind)-water.optics.w*.42,dot(domain,across));
    float macroVis=1.-smoothstep(.38,1.55,footprint/laceScale);
    float mesoVis=1.-smoothstep(.10,.62,footprint/laceScale);
    float microVis=1.-smoothstep(.04,.32,footprint/laceScale);
    float streak=.52,meso=.50,pores=.66,lace=.55;
    if(macroVis>0.){
        vec2 qStreak=windCoord*vec2(.40,2.30)*laceScale;
        float w0=valueNoise(qStreak*.46)-.5;
        vec2 warp=vec2(w0,-w0*.75);
        streak=mix(.52,valueNoise(qStreak+warp*.95),macroVis);
        if(mesoVis>0.){
            vec2 qMeso=(windCoord*vec2(1.22,2.05)+vec2(streak-.5,w0)*.75)*laceScale;
            meso=mix(.50,valueNoise(qMeso)*.65+valueNoise(qMeso*2.25+3.1)*.35,mesoVis);
        }
        if(microVis>0. && signal>.08){
            vec2 qMicro=(windCoord*vec2(3.35,4.35)+vec2(streak-.5,meso-.5)*.92)*laceScale;
            vec2 cells=foamCells(qMicro,clamp(footprint*.60,.008,.09));
            pores=mix(.66,cells.x,microVis);
            lace=mix(.55,cells.y,microVis);
        }
    }
    float breakup=(meso-.50)*.36+(streak-.50)*.22;
    float cellular=max(pores,lace*.78);
    float coreRaw=smoothstep(.13,.48,breaking+breakup);
    float contactCore=smoothstep(.09,.48,contactInner+(meso-.5)*.24)*mix(.60,1.,cellular);
    float core=max(coreRaw*mix(.44,1.,cellular)*(.78+.22*meso),contactCore);
    float halo=smoothstep(.10,.44,max(max(breaking,history*.48),contactInner*1.15)+breakup*.34);
    float streakMask=smoothstep(.26,.78,streak*.64+meso*.36);
    float webPattern=mix(.40,clamp(lace*1.02+pores*.22,0.,1.),microVis);
    float trail=smoothstep(.10,.48,history+(streak-.50)*.34+(meso-.50)*.22)*mix(.30,1.,streakMask)*webPattern;
    return vec3(clamp(core,0.,1.),clamp(halo,0.,1.),clamp(trail,0.,1.));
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
vec2 contactAndPath(float distanceMeters,inout float path,out float shallowFactor,float footprint){
    vec2 size=vec2(textureSize(opaqueDepth,0)),uv=gl_FragCoord.xy/water.wind.zw;
    float radius=clamp(.32*size.y/max(distanceMeters,1.),1.5,14.);
    float inner=0.,outer=0.;
    shallowFactor=0.;
    const vec2 primary[5]=vec2[5](vec2(0),vec2(.55,0),vec2(-.55,0),vec2(0,.55),vec2(0,-.55));
    vec2 wind=water.wind.xy;
    for(int i=0;i<5;i++){
        vec2 sampleUV=(floor((uv+primary[i]*radius/size)*size)+.5)/size;
        float z=textureLod(opaqueDepth,sampleUV,0.).r;
        if(z>=.999999)continue;
        vec3 delta=opaquePosition(sampleUV,z)-position;
        float horiz=length(delta.xz),vert=abs(delta.y);
        float downwind=max(0.,dot(-delta.xz,wind));
        inner=max(inner,(1.-smoothstep(.03,.38,horiz))*(1.-smoothstep(.05,.38,vert)));
        outer=max(outer,(1.-smoothstep(.12,1.12,max(0.,horiz-downwind*.35)))*(1.-smoothstep(.08,.55,vert)));
        if(i==0 && delta.y<0.)shallowFactor=1.-smoothstep(.08,1.35,length(delta));
    }
    if(max(inner,outer)>0. && distanceMeters<85.){
        const vec2 diag[4]=vec2[4](vec2(.78,.78),vec2(-.78,.78),vec2(.78,-.78),vec2(-.78,-.78));
        for(int i=0;i<4;i++){
            vec2 sampleUV=(floor((uv+diag[i]*radius/size)*size)+.5)/size;
            float z=textureLod(opaqueDepth,sampleUV,0.).r;
            if(z>=.999999)continue;
            vec3 delta=opaquePosition(sampleUV,z)-position;
            float horiz=length(delta.xz),vert=abs(delta.y);
            float downwind=max(0.,dot(-delta.xz,wind));
            inner=max(inner,(1.-smoothstep(.03,.38,horiz))*(1.-smoothstep(.05,.38,vert)));
            outer=max(outer,(1.-smoothstep(.12,1.12,max(0.,horiz-downwind*.35)))*(1.-smoothstep(.08,.55,vert)));
        }
    }
    float strength=max(0.,water.foam.w);
    if(max(inner,outer)>0. && strength>0.){
        float laceScale=max(.25,water.foam.z);
        vec2 drift=wind*water.optics.w*.34;
        vec2 cq=(domain-drift)*2.8*laceScale;
        float n=foamNoise(cq);
        float fine=foamNoise(cq*2.3+vec2(5.3,-3.1));
        vec2 cells=foamCells(cq*2.5,clamp(footprint*.55,.008,.10));
        float erodeInner=smoothstep(.16,.68,n*.62+fine*.38);
        float erodeOuter=smoothstep(.26,.78,n*.55+fine*.45);
        inner=smoothstep(.10,.70,inner*(.64+.55*erodeInner))*mix(.48,1.,max(cells.x,cells.y*.75))*strength;
        outer=smoothstep(.14,.76,outer*erodeOuter)*mix(.30,1.,cells.y*.85+cells.x*.30)*strength;
    } else {
        inner=0.;outer=0.;
    }
    return vec2(clamp(inner,0.,1.5),clamp(outer,0.,1.5));
}
void main(){
    float distanceMeters=length(p.eye.xyz-position);
    vec3 V=normalize(p.eye.xyz-position);
    if(oceanOrthographicView()){
        V=-oceanParallelRay();
        distanceMeters=abs(dot(p.eye.xyz-position,V));
    }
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
    vec3 N=normalize(vec3(slope.x,1,slope.y)),L=normalize(p.sun.xyz);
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
    vec3 clearSky=p.sun.w>.5?texture(skyView,skyUV(R)).rgb:mix(vec3(.14,.24,.34),vec3(.07,.18,.37),R.y);
    vec3 cloudPoint=position+R*(max(1.,water.cloud.x-position.y)/R.y);
    float cloud=1.-cloudVisibility(cloudPoint.xz-water.cloudProjection.yz);
    vec3 sky=mix(clearSky,vec3(.28,.32,.38),cloud*.62);
    if(water.cloudProjection.x>.5){
        vec4 clip=water.cloudVP*vec4(cloudPoint,1.);
        vec2 uv=clip.xy/max(.001,clip.w)*.5+.5;
        float edge=min(min(uv.x,uv.y),min(1.-uv.x,1.-uv.y));
        vec4 prior=textureLod(priorClouds,clamp(uv,0.,1.),0.);
        if(clip.w>0.)sky=mix(sky,clearSky*prior.a+prior.rgb,.72*smoothstep(0.,.12,edge));
    }
    float fresnel=.0204+.9796*pow(1.-nv,5.);
    float glint=.82*ggxSun(nh,nv,nl,vh,sharp)+.18*ggxSun(nh,nv,nl,vh,wide);
    vec3 sunlight=surfaceSunlight(position.y,L.y);
    float path=max(0.,water.optics.y+position.y-p.eye.w)/max(.12,-refract(-V,N,1./1.333).y);
    float shallowFactor=0.;
    vec2 contact=contactAndPath(distanceMeters,path,shallowFactor,footprint);
    vec3 transmittance=exp(log(clamp(water.tint.rgb,.001,.995))*path/max(.01,water.optics.x));
    vec3 skylight=p.sun.w>.5?texture(skyView,skyUV(vec3(0.,1.,0.))).rgb:vec3(.22,.30,.42);
    vec3 diffuseSky=vec3(.28,.40,.51)+1.5*skylight;
    vec3 body=water.scattering.rgb*(1.-transmittance)*(diffuseSky+.62*nl*visibility)*water.subsurface.w;
    body+=vec3(.008,.019,.029)*transmittance;
    // Soft shallow aerated teal scatter around immersed hulls instead of a hard dark depth cutout.
    vec3 shallowTint=water.tint.rgb*vec3(.08,.16,.17)*(diffuseSky+.55*nl*visibility);
    body=mix(body,body*.82+shallowTint,shallowFactor*.42);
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
    float coverage=max(0.,water.foam.x);
    float windFacing=smoothstep(-.08,.55,-dot(N.xz,water.wind.xy));
    float crestBand=smoothstep(.05,.72,heightNorm);
    float steepCrest=smoothstep(.20,.66,length(N.xz))*crestBand;
    float folding=smoothstep(.04,.40,swellSlope.z);
    float activeCrest=clamp(folding*.88+steepCrest*(.38+.62*windFacing),0.,1.);
    float crestSeed=foam*(.32+.92*activeCrest)+max(0.,coverage-1.)*.32*steepCrest*(folding*.75+.55*windFacing);
    float breaker=clamp(crestSeed*clamp(.70+.36*coverage,0.,1.75),0.,1.25);
    float residual=clamp(foam*(.64+.40*coverage)*smoothstep(.03,.24,foam)+breaker*.44+contact.y*1.2,0.,1.30);
    vec3 layers=foamLayers(max(breaker,contact.x*.94),residual,contact.x,footprint);
    vec3 foamLight=vec3(.88,.92,.93)*(vec3(.14)+.66*skylight+sunlight*(.18+.82*nl)*visibility/pi);
    radiance=mix(radiance,foamLight*vec3(.22,.66,.68),.34*layers.y);
    radiance=mix(radiance,foamLight*.87,layers.z*.88);
    radiance=mix(radiance,foamLight,layers.x);
    if(p.sun.w>.5){
        vec2 uv=skyUV(-V);vec4 air=texture(aerial,vec3(uv,clamp(log2(1.+distanceMeters)/16.,0.,1.)));
        radiance=radiance*air.a+air.rgb;
        float layer=1.-smoothstep(water.fog.x,water.fog.y,.5*(p.eye.y+position.y));
        float haze=1.-exp(-layer*distanceMeters/max(1.,water.fog.z));
        vec3 horizon=texture(skyView,skyUV(normalize(vec3(-V.x,.002,-V.z)))).rgb;
        float farFade=smoothstep(.28,.82,distanceMeters/p.levels.w);
        vec3 fogColor=mix(horizon*water.cloud.yzw,horizon,farFade);
        radiance=mix(radiance,fogColor,haze*.62);
        radiance=mix(radiance,horizon,farFade);
    }
    color=vec4(radiance,1.);
}

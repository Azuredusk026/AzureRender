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
const float pi=3.14159265359;
#include "features/atmosphere/sky_coordinates.glsl"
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
// The difference between the two closest cell distances vanishes along a foam film.
float foamFilm(vec2 q) {
    vec2 cell=floor(q),local=fract(q);
    float nearest=8.,second=8.;
    for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
        vec2 offset=vec2(x,y),d=offset+.15+.70*cellPoint(cell+offset)-local;
        float r=dot(d,d);
        second=min(second,max(nearest,r));nearest=min(nearest,r);
    }
    return sqrt(second)-sqrt(nearest);
}
float valueNoise(vec2 q){
    vec2 i=floor(q),f=fract(q);f=f*f*(3.-2.*f);
    return mix(mix(cellPoint(i).x,cellPoint(i+vec2(1,0)).x,f.x),
               mix(cellPoint(i+vec2(0,1)).x,cellPoint(i+1.).x,f.x),f.y);
}
float foamCoverage(float source,float footprint){
    vec2 advected=domain-water.wind.xy*water.optics.w*.28;
    vec2 q=advected*vec2(2.6,3.8);
    q+=.7*vec2(valueNoise(q*.32),valueNoise(q*.32+11.));
    float breakup=.52*valueNoise(q*1.4)+.31*valueNoise(q*3.5)+.17*valueNoise(q*7.1);
    float threshold=source*(.23+.17*breakup);
    float aa=clamp(footprint*2.,.014,.15);
    float lace=1.-smoothstep(threshold-aa,threshold+aa,foamFilm(q));
    float fine=1.-smoothstep(.02,.13,foamFilm(q*2.31+3.));
    float core=smoothstep(.58,.94,source+.55*(breakup-.52));
    float trail=smoothstep(.16,.60,source)*(.76*lace+.24*fine);
    float coverage=mix(trail,1.,core);
    // Integrate the unresolved films, preserving the area of broken whitecaps.
    float mean=mix(.29*smoothstep(.16,.60,source),1.,smoothstep(.58,.94,source));
    return mix(coverage,mean,smoothstep(.09,.42,footprint));
}
vec2 microSlope(vec2 pos,float footprint){
    vec2 along=water.wind.xy,across=vec2(-along.y,along.x),q=vec2(dot(pos,along),dot(pos,across));
    const vec2 dirs[4]=vec2[4](vec2(.88,.475),vec2(.97,-.243),vec2(.68,.733),vec2(.72,-.694));
    const float periods[4]=float[4](.62,.33,.17,.093);
    vec2 slope=vec2(0.);
    for(int i=0;i<4;++i){
        float k=2.*pi/periods[i],gain=1.-smoothstep(.18,.58,footprint/periods[i]);
        float phase=k*dot(q,dirs[i])-sqrt(9.81*k)*water.optics.w+.55*sin(.7*q.y+.3*q.x);
        slope+=dirs[i]*(.033-.004*float(i))*gain*cos(phase);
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
float contactAndPath(float distanceMeters,inout float path){
    vec2 size=vec2(textureSize(opaqueDepth,0)),uv=gl_FragCoord.xy/water.wind.zw;
    float radius=clamp(.24*size.y/max(distanceMeters,1.),1.,10.);
    float coverage=0.;
    const vec2 offsets[5]=vec2[5](vec2(0),vec2(1,0),vec2(-1,0),vec2(0,1),vec2(0,-1));
    for(int i=0;i<5;i++){
        vec2 sampleUV=(floor((uv+offsets[i]*radius/size)*size)+.5)/size;
        float z=textureLod(opaqueDepth,sampleUV,0.).r;
        if(z>=.999999)continue;
        vec3 delta=opaquePosition(sampleUV,z)-position;
        coverage=max(coverage,(1.-smoothstep(.09,.48,length(delta.xz)))*(1.-smoothstep(.15,.62,abs(delta.y))));
        if(i==0 && delta.y<0.)path=min(path,length(delta));
    }
    return coverage;
}
void main(){
    float distanceMeters=length(p.eye.xyz-position);
    float footprint=max(length(dFdx(domain)),length(dFdy(domain)));
    vec2 slope=swellSlope.xy;float foam=0.;
    for(int i=0;i<int(p.levels.y);i++){
        float size=water.lengths[i],weight=cascadeWeight(i,distanceMeters);
        vec4 nf=texture(normalsFoam,vec3(domain/size+.5/vec2(textureSize(normalsFoam,0).xy),i));
        // Filter the unresolved part of a cascade into the specular lobe.
        float resolved=1.-smoothstep(.018,.11,footprint/size);
        slope+=weight*resolved*nf.xz/max(.12,nf.y);// Short ripples perforate foam; a breaker core needs longer waves.
        float breakerWeight=i==0?.16:(i==1?.46:1.);
        foam=max(foam,weight*breakerWeight*nf.w);
    }
    slope+=microSlope(domain,footprint);
    vec3 N=normalize(vec3(slope.x,1,slope.y)),V=normalize(p.eye.xyz-position),L=normalize(p.sun.xyz);
    float visibility=cloudVisibility(position.xz);
    float nv=clamp(dot(N,V),.018,1.),nl=max(0.,dot(N,L));
    vec3 H=normalize(V+L);
    float nh=clamp(dot(N,H),0.,1.),vh=max(0.,dot(V,H));
    float variance=clamp(.15*(dot(dFdx(N),dFdx(N))+dot(dFdy(N),dFdy(N))),0.,.0016);
    float roughness=water.tint.w;
    float sharp=pow(pow(roughness*(.025/.14),4.)+variance,.25);
    float wide=pow(pow(roughness,4.)+variance,.25);
    vec3 R=reflect(-V,N);
    // Filter the fraction of reflected directions above the water horizon.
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
        if(clip.w>0.)sky=mix(sky,sky*prior.a+prior.rgb,smoothstep(0.,.12,edge));
    }
    float fresnel=.0204+.9796*pow(1.-nv,5.);
    float glint=.28*ggxSun(nh,nv,nl,vh,sharp)+.72*ggxSun(nh,nv,nl,vh,wide);
    vec3 sunlight=p.light.rgb*mix(vec3(1.,.63,.33),vec3(1.,.98,.91),smoothstep(.15,.78,L.y));
    float path=max(0.,water.optics.y+position.y-p.eye.w)/max(.12,-refract(-V,N,1./1.333).y);
    float contact=contactAndPath(distanceMeters,path);
    vec3 transmittance=exp(log(clamp(water.tint.rgb,.001,.995))*path/max(.01,water.optics.x));
    vec3 body=water.scattering.rgb*(1.-transmittance)*(.32+.72*nl*visibility)*water.subsurface.w;
    body+=vec3(.008,.021,.026)*transmittance;
    float height=swellSlope.w/max(.1,water.optics.z);
    float ridge=smoothstep(-.035,.42,height);
    float squeeze=smoothstep(.004,.085,swellSlope.z);
    float crest=ridge*(.44+.60*water.subsurface.y*squeeze+.16*smoothstep(.10,.42,length(slope)));
    float back=pow(max(0.,dot(V,-normalize(L+N*.45))),3.)+.2*nl;
    vec3 transmitted=sunlight*vec3(.025,.42,.23)*water.tint.rgb*back*crest*visibility
                    *water.subsurface.x*water.subsurface.z;
    float trough=(1.-smoothstep(-.36,.05,height))*(1.-smoothstep(.03,.36,nl));
    sky*=skyVisibility*water.scattering.w*(1.-.32*trough*(1.-nv));
    vec3 radiance=mix(body,sky,fresnel)+transmitted*(1.-.68*fresnel)+sunlight*min(glint,8.)*visibility;
    float source=max(foam*mix(.34,1.,ridge),smoothstep(.038,.12,swellSlope.z)*ridge*.7);
    float whitewater=foamCoverage(max(source,contact),footprint);
    vec3 skylight=p.sun.w>.5?texture(skyView,skyUV(vec3(0.,1.,0.))).rgb:vec3(.22,.30,.42);
    vec3 foamLight=vec3(.87,.91,.92)*(vec3(.13)+.65*skylight+sunlight*(.16+.84*nl)*visibility/pi);
    radiance=mix(radiance,foamLight,whitewater);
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

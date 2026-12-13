// Add the solar image after measuring visibility. The cloud layer also
// attenuates the broad atmospheric aureole in the sky pass.
vec3 solarDiffraction(vec2 uv,vec4 image){
    vec2 size=vec2(textureSize(sceneDepth,0));
    vec2 pixel=(uv-image.xy)*size;
    float r=max(.75,image.z);
    float distance=length(pixel);
    float reach=min(.30*size.y,22.*r);
    if(distance>reach)return vec3(0.);
    float visibility=0.;
    // Stagger the disc samples vertically so a flat silhouette never
    // obscures several paths at once.
    const vec2 taps[9]=vec2[9](vec2(0.),vec2(.62,.18),vec2(-.62,-.18),
        vec2(-.68,.36),vec2(.68,-.36),vec2(.31,.55),vec2(-.31,-.55),
        vec2(-.22,.78),vec2(.22,-.78));
    for(int i=0;i<9;i++){
        vec2 q=image.xy+taps[i]*r/size;
        float uncovered=textureLod(sceneDepth,q,0.).r>=.999999?1.:0.;
        float T=p.sun.w>.5?textureLod(cloudTransmittance,q,0.).a:1.;
        visibility+=uncovered*T/9.;
    }
    float radius=max(.0005,p.solar.w);
    float altitudeCosine=p.sun.y;
    float grazing=1.-smoothstep(radius,2.5*radius,abs(p.sun.y));
    float visibleSky=textureLod(sceneDepth,uv,0.).r>=.999999?1.:0.;
    if(visibility<.001 && (grazing<=0. || visibleSky<.5))return vec3(0.);
    // Near the horizon, test each ray against the planet. A setting disk
    // loses its lower limb first, even when its centre is already hidden.
    if (p.sun.y<.04 && distance<1.65*r) {
        vec4 farPoint=p.inverseViewProjection*vec4(uv*2.-1.,1.,1.);
        vec4 nearPoint=p.inverseViewProjection*vec4(uv*2.-1.,0.,1.);
        vec3 direction=normalize(farPoint.xyz*nearPoint.w-nearPoint.xyz*farPoint.w);
        altitudeCosine=mix(direction.y,p.sun.y,smoothstep(1.1,1.65,distance/r));
    }
    vec3 glow=sampleSolarDisk(opticalTable,p.shell.xy,p.shell.z,p.sun.y,radius)*p.solar.rgb;
    vec3 source=glow;
    if (distance<1.65*r && p.sun.y<.04)
        source=sampleAtmosphereTransmittance(opticalTable,p.shell.xy,p.shell.z,altitudeCosine)*p.solar.rgb;
    float radial=distance/r;
    float localT=p.sun.w>.5?textureLod(cloudTransmittance,uv,0.).a:1.;
    float direct=mix(min(localT,visibility),localT,grazing);
    // A resolved disk survives clear paths. A cloud redistributes the core
    // over a much wider solid angle, leaving a soft maximum inside the cloud.
    float clear=smoothstep(.32,.92,direct);
    float blur=.95/r+.125+.42*(1.-clear);
    float limb=1.-smoothstep(1.-blur,1.+blur,radial);
    float disk=visibleSky*limb*pow(direct,4.)*clear;
    // Integrate the vanishing sliver below the horizon over a finite
    // footprint, with the tangent corrected for the height of the camera.
    float h=max(0.,p.shell.z);
    float elevation=p.sun.y+atmosphereHorizonDistance(p.shell.x,h)/(p.shell.x+h);
    disk*=smoothstep(-radius,.15*radius,elevation);
    float veil=exp(-.52*radial)*1.36+exp(-.14*radial)*.15;
    float scatter=visibility*(1.-visibility)*exp(-.18*radial)*.38;
    float width=.65+.15*r;
    vec2 axes=pixel/width;
    float crossLight=dot(1./(1.+axes*axes),vec2(1.))*exp(-.31*radial);
    float lens=visibility*visibility*(veil+.049*crossLight*smoothstep(.71,.98,visibility));
    float fade=1.-smoothstep(.58,1.,distance/reach);
    return image.w*(source*(9.*disk)+glow*fade*(lens+scatter*localT));
}

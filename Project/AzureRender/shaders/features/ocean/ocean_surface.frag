#version 450
#extension GL_GOOGLE_include_directive : require
#include "ocean_surface.glsl"
#include "shore_chart.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec4 swellSlope;
layout(location=2) in vec2 domain;
layout(location=3) in vec4 swash;
layout(location=4) in vec4 shoreFoam;
layout(location=5) in vec2 shoreSlope;
layout(location=6) in vec2 orbitalVelocity;
layout(location=0) out vec4 color;
layout(binding=1) uniform sampler2DArray normalsFoam;
layout(binding=2) uniform sampler2D skyView;
layout(binding=3) uniform sampler2D cloudShadow;
layout(binding=5) uniform sampler3D aerial;
#define OCEAN_SHORE_SAMPLE
#include "ocean_waterline.glsl"
#undef OCEAN_SHORE_SAMPLE
layout(binding=7) uniform sampler2D priorClouds;
layout(binding=8) uniform sampler2D atmosphereTransmittance;
layout(binding=9) uniform sampler2D foamDetail;
const float pi=3.14159265359;
#include "ocean_shoreline.glsl"
#include "features/atmosphere/sky_coordinates.glsl"
#include "features/atmosphere/sampled_transmittance.glsl"

vec3 surfaceSunlight(float altitude, float sunCosine) {
    if (p.sun.w < .5)
        return p.light.rgb * mix(vec3(1.,.63,.33), vec3(1.,.98,.91), smoothstep(.15,.78,sunCosine));

    return p.light.rgb * sampleSolarDisk(atmosphereTransmittance,water.planetRadiusAndHeight,altitude,sunCosine,.006);
}

float cloudVisibility(vec2 xz){
    float span=max(1.,p.light.w),texel=span/128.;
    vec2 uv=(xz-floor(p.eye.xz/texel)*texel)/span+.5;
    return p.light.w>.5?mix(1.,texture(cloudShadow,clamp(uv,0.,1.)).r,
        1.-smoothstep(.43,.50,max(abs(uv.x-.5),abs(uv.y-.5)))):1.;
}
// Coordinates are in metres along and across the wind. The two offset
// samples reset only at zero weight, so local flow cannot stretch indefinitely.
vec4 advectedFoam(vec2 uv, vec2 velocity, vec2 dx, vec2 dy, float time) {
    vec2 phase = fract(time * .46 + vec2(0., .5));
    float blend = smoothstep(0., 1., abs(phase.x * 2. - 1.));
    vec4 a = textureGrad(foamDetail, uv - velocity * phase.x, dx, dy);
    vec4 b = textureGrad(foamDetail, uv - velocity * phase.y + vec2(.317, .691), dx, dy);
    float contrast = inversesqrt(blend * blend + (1. - blend) * (1. - blend));
    return clamp(.5 + (mix(a, b, blend) - .5) * contrast, 0., 1.);
}

// Largest squared distance on the displaced surface per metre in the
// advected chart. Cancelling the screen basis keeps grazing views neutral.
float foamStretch(vec3 px, vec3 py, vec2 ux, vec2 uy) {
    vec3 u = px * uy.y - py * ux.y;
    vec3 v = py * ux.x - px * uy.x;
    float det = ux.x * uy.y - uy.x * ux.y;
    vec2 delta = vec2(dot(u,u) - dot(v,v), 2. * dot(u,v));
    float largest = .5 * (dot(u,u) + dot(v,v) + length(delta));
    return smoothstep(1.25 * 1.25, 1.90 * 1.90, largest / max(1e-24, det * det));
}

// Independent projections stay anchored in the wind frame. Blend samples,
// not coordinates, so a turning crest cannot drag a pore across the tile.
vec4 slopeFoam(vec3 q, vec3 dx, vec3 dy, vec3 weight) {
    vec4 top = textureGrad(foamDetail, q.xy, dx.xy, dy.xy);
    vec4 side = textureGrad(foamDetail, q.zy, dx.zy, dy.zy);
    vec4 front = textureGrad(foamDetail, q.xz, dx.xz, dy.xz);
    return top * weight.z + side * weight.x + front * weight.y;
}

vec3 shadeFoam(vec3 radiance, vec3 N, vec3 L, vec3 sunlight, vec3 skylight, float visibility,
               float breaker, float history, float heightNorm, float trough, vec2 contact) {
    // Keep deep-water foam on its original moving chart all the way to
    // the hull. The beach alone transitions to the bed-relative chart.
    vec2 hullContact = water.shore.x<=0. ? contact : vec2(0.);
    if (water.shore.x<=0.) contact = vec2(0.);
    vec2 along = water.wind.xy;
    mat2 windFrame = mat2(along, vec2(-along.y, along.x));
    vec2 displacement = position.xz - domain;
    // A material point follows both the swell and the FFT displacement.
    // The thin meniscus has a separate, solid-relative contact chart.
    vec2 material = domain * windFrame;
    vec2 shore = (domain + .48 * displacement + .24 * swellSlope.xy) * windFrame;
    float contactWeight = smoothstep(0., .02, contact.x);
    vec2 coords = mix(material, shore, contactWeight);
    float carried = swash.x * swash.z;
    // Limit distortion of the pore texture across the few centimetres
    // between the moving sheet and stationary grains on a rock.
    vec2 travel = shoreFoam.zw * inversesqrt(1. + 12. * dot(shoreFoam.zw, shoreFoam.zw));
    vec2 wetUV = (position.xz - travel) * windFrame * (water.foam.z / 4.6);
    vec2 wetDx = dFdx(wetUV), wetDy = dFdy(wetUV);
    float scale = max(.25, water.foam.z);
    vec2 uv = coords * scale / 4.6;
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    vec3 projected = vec3(position.xz * windFrame, position.y - p.eye.w);
    vec3 px = dFdx(projected), py = dFdy(projected);
    float time = water.optics.w;
    float driftSpeed = water.cloudProjection.w / 4.6;
    uv.x -= mix(driftSpeed, .082, contactWeight) * time * scale;
    vec2 slope = mix(N.xz, swellSlope.xy, .50) * windFrame;
    vec2 velocity = (.039 * slope + vec2(.088, .007) * contactWeight) * scale;
    if (max(max(breaker, history), max(contact.x,hullContact.x)) < .018) return radiance;

    vec4 detail = advectedFoam(uv + .010 * slope, velocity, dx * 1.45, dy * 1.45, time);
    vec2 drift = vec2(contact.x > 0. ? .27 : .58, .68);
    // The streak field moves with the continuous wind offset in uv. Only
    // the pore field needs the two-phase reset for local velocity gradients.
    vec2 ribbonUV = uv * drift + vec2(.43, .17);
    vec2 ribbonDx = dx * drift, ribbonDy = dy * drift;
    float footprint2 = max(dot(ribbonDx, ribbonDx), dot(ribbonDy, ribbonDy));
    float lod = .5 * log2(max(footprint2, 1e-12)) + log2(float(textureSize(foamDetail, 0).x));
    vec2 ribbon = textureLod(foamDetail, ribbonUV, lod).rg;
    float correction = foamStretch(px, py, dx * (4.6 / scale), dy * (4.6 / scale));
    if (correction > .0 && contact.x <= .0) {
        vec3 face = cross(px, py);
        vec3 weights = face * face;
        weights /= max(1e-24, weights.x + weights.y + weights.z);
        // Preserve the vertical coordinate on steep faces and carry the
        // horizontal footprint with the same chart as the retained bubbles.
        vec3 q = vec3(uv, projected.z * (scale / 4.6));
        vec3 gx = vec3(dx, px.z * scale / 4.6), gy = vec3(dy, py.z * scale / 4.6);
        vec4 pores = slopeFoam(q, gx, gy, weights);
        vec3 band = vec3(.61, .68, .68);
        vec2 lace = slopeFoam(q * band + vec3(.43, .17, .63), gx * band, gy * band, weights).rg;
        lace.g = mix(lace.g, lace.r, .58);
        detail = mix(detail, pores, correction);
        ribbon = mix(ribbon, lace, correction);
    }
    if (carried > 0.) {
        // Interpolate filtered samples. Blending two translating coordinates
        // would make the stretch at the coupling boundary grow with uptime.
        vec2 eddy = textureGrad(foamDetail, wetUV * .24, wetDx * .24, wetDy * .24).rg - .5;
        vec4 film = textureGrad(foamDetail, wetUV + .052 * eddy, wetDx, wetDy);
        breaker *= mix(1., clamp(.88 + 1.65 * eddy.x + .45 * eddy.y, .21, 1.35), carried);
        history *= mix(1., clamp(1.08 + .94 * eddy.x, .6, 1.45), carried);
        vec2 band = vec2(.74, .39);
        vec2 lace = textureGrad(foamDetail, wetUV * band + .23, wetDx * band, wetDy * band).rg;
        detail = mix(detail, film, carried);
        ribbon = mix(ribbon, lace, carried);
    }
    float thread = .75 * ribbon.g + .25 * detail.g;
    // Use a shorter coherence length for loose foam on the wave face.
    if (contact.x <= .0)
        thread = mix(thread, .57 * ribbon.r + .43 * detail.r, .56);
    float pores = smoothstep(.12, .81, detail.r);
    float filament = smoothstep(.36, .72, thread + .12 * (detail.r - .5));
    float crest = smoothstep(.09, .69, breaker) * (1. - .72 * trough);
    float strands = smoothstep(mix(.16, .075, carried), mix(.72, .61, carried), history) * filament;
    float bubbles = smoothstep(.34, .77, detail.r + .38 * (thread - .5));
    float contactErosion = smoothstep(.21, .69, detail.g + .48 * (detail.r - .5) + .20 * heightNorm);
    float impact = contact.y * (.43 + .57 * filament);
    float lip = sqrt(contact.x) * (.30 + .70 * contactErosion);
    float rim = clamp(water.foam.w * (.24 * contact.x * contactErosion + 3.4 * impact * lip), 0., 1.);
    float cap = crest * (.16 + .50 * pores + .47 * filament);
    // Break up the lip in the advected water coordinates. A continuous
    // dense rim would mark the wet/dry boundary even on a draining beach.
    float islands = smoothstep(.25, .72, .54 * ribbon.r + .24 * ribbon.g + .22 * detail.r);
    cap *= mix(1., .10 + 1.12 * islands, carried);
    strands *= mix(1., .30 + .92 * islands, carried);
    float surface = max(cap, .86 * strands * (.39 + .61 * bubbles));
    surface = max(surface, rim * (.45 + .55 * bubbles));
    float air = max(.44 * history, max(breaker, rim)) * (.22 + .78 * ribbon.r);

    vec2 micro = windFrame * (detail.ba * 2. - 1.);
    vec3 normal = normalize(N + .22 * vec3(micro.x, 0., micro.y));
    float direct = max(0., dot(normal, L)) * visibility;
    float daylight = p.sun.w > .5 ? smoothstep(-.13, .065, L.y) : 1.;
    vec3 sky = (vec3(.145, .196, .22) * mix(.028, 1., daylight) + 1.18 * skylight) * (.48 + .52 * normal.y);
    sky += sunlight * (.085 + .12 * crest) * (.3 + .7 * visibility) * (1. - .85 * trough);
    vec3 foamLight = sky + sunlight * vec3(1., .93, .80) * direct / pi;
    float backlit = (1. - direct) * (.46 + .54 * trough);
    foamLight *= mix(vec3(1.), vec3(.40, .70, .80), backlit);
    vec3 submerged = vec3(.075, .55, .53) * (sky + sunlight * (.10 + .14 * direct) * visibility);
    radiance = mix(radiance, submerged, .35 * clamp(air, 0., 1.));
    // A wet, shadowed meniscus under the breaking lip softens the seam.
    radiance = mix(radiance, foamLight, clamp(surface, 0., 1.));
    if (contact.x > .0) {
        float packedColor = imageLoad(opaqueDepth, ivec2(gl_FragCoord.xy)).g;
        vec3 hull = unpackUnorm4x8(floatBitsToUint(packedColor)).rgb;
        hull /= max(1. - hull, vec3(.004));
        float retreat = 1. - impact;
        float wet = smoothstep(.17, 1., contact.x);
        float occlusion = .13 * contact.x * retreat;
        vec3 wash = mix(radiance, submerged, .23 * retreat * wet);
        float trail = smoothstep(.48, .68, thread + .12 * (detail.r - .5));
        float wisps = 4. * contact.x * (1. - contact.x) * trail * retreat;
        wash = mix(wash, foamLight, .36 * wisps * min(1., water.foam.w));
        wash += foamLight * (.12 * contact.x * retreat * (.25 + .75 * filament));
        radiance = mix(wash * (1. - occlusion), hull, wet * (.96 - .84 * impact));
    }
    if (hullContact.x > 0.) {
        // An advancing crest entrains bubbles. Let receding facets reveal
        // the original colour instead of stamping opaque depth on the water.
        float gap = hullContact.x;
        float approach = hullContact.y;
        float entrained = breaker+.31*history+.24*swellSlope.z+.39*max(0.,approach);
        float pressure = smoothstep(-.12,.69,approach)*smoothstep(.045,.54,entrained);
        float lace = smoothstep(.28,.67,.55*detail.r+.45*thread);
        float broken = smoothstep(.1,.91,gap + .42*(ribbon.r-.55));
        float density = water.foam.w*pressure*broken*lace;
        float froth = density/(1.+density)*(.46+.54*bubbles);
        float shadow = .23*smoothstep(.04,.97,gap)*(1.-.72*crest);
        radiance = mix(radiance*(1.-shadow),foamLight,froth);
    }
    return radiance;
}

vec2 microSlope(vec2 pos,float footprint){
    vec2 along=water.wind.xy,across=vec2(-along.y,along.x),q=vec2(dot(pos,along),dot(pos,across));
    const vec2 dirs[3]=vec2[3](vec2(.89,.456),vec2(.96,-.280),vec2(.71,.704));
    const float periods[3]=float[3](.42,.23,.12);
    const float amps[3]=float[3](.0065,.0055,.003);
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
#ifdef AZURE_OCEAN_INTERFACE
#include "ocean_interface.glsl"
#endif
void main(){
    float distanceMeters=length(p.eye.xyz-position);
    vec3 V=normalize(p.eye.xyz-position);
    if(oceanOrthographicView()){
        V=-oceanParallelRay();
        distanceMeters=abs(dot(p.eye.xyz-position,V));
    }
    float footprint=max(length(dFdx(domain)),length(dFdy(domain)));
    // Replace the long-wave slope progressively. The remaining fraction
    // of every FFT band retains the original offshore accumulation order.
    float ripples = mix(.16, 1., smoothstep(.015, .39, swash.y));
    vec2 slope = mix(swellSlope.xy, shoreSlope, swash.x);
    float foam=0.,unresolvedVariance=0.;
    const vec4 foamWeights=vec4(.55,1.,.94,.72);
    vec2 normalSize=vec2(textureSize(normalsFoam,0).xy);
    float nearWeight = 1. - smoothstep(8., 38., distanceMeters);
    float filterWidth = footprint * normalSize.x;
    for(int i=0;i<int(p.levels.y);i++){
        float size=water.lengths[i],weight=cascadeWeight(i,distanceMeters);
        vec2 uv=domain/size+.5/normalSize;
        float lod = log2(max(1., filterWidth / size)) * .80;
        vec4 nf=textureLod(normalsFoam,vec3(uv,i),lod);
        float normalLen=clamp(length(nf.xyz),.01,1.);
        float toksvigVar=clamp((1.-normalLen)/normalLen,0.,1.);
        unresolvedVariance+=weight*weight*toksvigVar;
        float resolved = 1. - nearWeight * (i == 0 ? .37 : (i == 1 ? .10 : 0.));
        resolved *= mix(1., ripples * (1. - shoreBand(i, int(p.levels.y))), swash.x);
        slope+=weight*resolved*nf.xz/max(.12,nf.y);
        foam=max(foam,foamWeights[i]*weight*nf.w);
    }
    if(distanceMeters<10.)
        slope+=microSlope(domain,footprint)*((1.-smoothstep(2.5,10.,distanceMeters))*mix(1.,ripples,swash.x));
    vec3 N=normalize(vec3(slope.x,1,slope.y)),L=normalize(p.sun.xyz);
    float visibility=cloudVisibility(position.xz);
    float nv=clamp(dot(N,V),.018,1.),nl=max(0.,dot(N,L));
    vec3 H=normalize(V+L);
    float nh=clamp(dot(N,H),0.,1.),vh=max(0.,dot(V,H));
    vec3 normalDx=dFdx(N),normalDy=dFdy(N);
    // Resolve the slope covariance in the direction of the reflected sun.
    // The perpendicular component broadens the glint less than the radial one.
    vec3 radial = H - nh * N;
    radial *= inversesqrt(max(dot(radial, radial), 1e-6));
    vec2 spread = vec2(dot(normalDx, radial), dot(normalDy, radial));
    float pixelVariance = .035 * (dot(normalDx,normalDx) + dot(normalDy,normalDy))
                        + .055 * dot(spread, spread);
    float totalVar = pixelVariance + unresolvedVariance;
    float sharpBase = water.tint.w * (.019 / .14);
    float wideBase = water.tint.w * (.060 / .14);
    float sharp = sqrt(sharpBase * sharpBase + min(.31 * totalVar, .065));
    float wide = sqrt(wideBase * wideBase + min(.39 * totalVar, .096));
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
#ifdef AZURE_OCEAN_INTERFACE
    float fresnel=dielectric(nv,1./water.extinctionAndIor.a);
#else
    float fresnel=.0204+.9796*pow(1.-nv,5.);
#endif
    float glint=.90*ggxSun(nh,nv,nl,vh,sharp)+.10*ggxSun(nh,nv,nl,vh,wide);
    float masking = inversesqrt(1. + 1.3 * totalVar / max(.015, nv * nv));
    fresnel *= mix(1., masking, nearWeight);
    vec3 sunlight=surfaceSunlight(position.y,L.y);
    float path=max(0.,water.optics.y+position.y-p.eye.w)/max(.12,-refract(-V,N,1./1.333).y);
    vec3 transmittance=exp(log(clamp(water.tint.rgb,.001,.995))*path/max(.01,water.optics.x));
    vec3 skylight=p.sun.w>.5?texture(skyView,skyUV(vec3(0.,1.,0.))).rgb:vec3(.22,.30,.42);
    vec3 diffuseSky=vec3(.28,.40,.51)+1.5*skylight;
    vec3 body=water.scattering.rgb*(1.-transmittance)*(diffuseSky+.62*nl*visibility)*water.subsurface.w;
    body+=vec3(.008,.019,.029)*transmittance;
    float heightNorm=swellSlope.w/max(2.,water.optics.z);
    ShoreSample shore;
    vec2 contact = waterline(ivec2(gl_FragCoord.xy), gl_FragCoord.z, position, V,
                             domain, heightNorm, swellSlope.z, orbitalVelocity, shore).xy;
    float crestPinch=smoothstep(.08,.55,swellSlope.z);
    float ridge=smoothstep(.28,.90,heightNorm)*(.35+.65*crestPinch);
    float crest=ridge*water.subsurface.y;
    float back=pow(max(0.,dot(V,-normalize(L+N*.35))),4.)+.14*pow(max(0.,dot(V,-L)),2.);
    vec3 transmitted=sunlight*vec3(.02,.40,.44)*back*crest*visibility
                    *water.subsurface.x*water.subsurface.z;
    float trough=(1.-smoothstep(-.36,.05,heightNorm))*(1.-smoothstep(.03,.36,nl));
    sky*=skyVisibility*water.scattering.w*(1.-.24*trough*(1.-nv));
    // Low facets in the lee lose the broad sky reflection to neighbouring
    // waves. Preserve the narrow solar peak and the exposed breaking crests.
    float shelter = nearWeight * (1. - .42 * ridge) * (1. - .39 * nl) * (1. - .78 * swash.x);
    float focused = smoothstep(.15, 2.65, glint);
    fresnel *= 1. - .73 * shelter;
    if (contact.x <= .0 || water.shore.x<=0.) fresnel *= 1. - .18 * nearWeight * (1. - focused);
    glint *= 1. - .83 * shelter * (1. - focused);
    if (water.bed.w > 0.) {
        float film = swash.x * (1. - smoothstep(.025, .28, swash.y));
        glint = mix(glint, glint / (1. + glint * 1.65), film);
        fresnel *= 1. - .3 * film;
        // A facet below the sky horizon reflects neighbouring water.
        fresnel *= 1. - .84 * (1. - skyVisibility) * swash.x;
    }
    // Forward scatter through the crest and into shaded water below.
    vec3 fill = water.scattering.rgb * vec3(.27, 1.32, 2.14);
    fill *= (1. - transmittance) * water.subsurface.w;
    float shade = (1. - smoothstep(.0, .55, nl * visibility)) * (1. - ridge);
    fill *= 1. - .12 * shade * (1. - focused) * (water.shore.x<=0. ? 1. : 1.-step(1e-6,contact.x));
    body += fill * nearWeight * (.54 + .45 * visibility + .48 * back) * (.85 + .30 * N.y);
    float coverage=max(0.,water.foam.x);
    float windFacing=smoothstep(-.08,.55,-dot(N.xz,water.wind.xy));
    float crestBand=smoothstep(.05,.72,heightNorm);
    float steepCrest=smoothstep(.20,.66,length(N.xz))*crestBand;
    float folding=smoothstep(.04,.40,swellSlope.z);
    float activeCrest=clamp(folding*.88+steepCrest*(.38+.62*windFacing),0.,1.);
    float crestSeed=foam*(.32+.92*activeCrest)+max(0.,coverage-1.)*.32*steepCrest*(folding*.75+.55*windFacing);
    float breaker=clamp(crestSeed*clamp(.70+.36*coverage,0.,1.75),0.,1.25);
    float residual=clamp(foam*(.64+.40*coverage)*smoothstep(.03,.24,foam)+breaker*.44,0.,1.30);
    shadeShoreline(body,breaker,residual,contact,shore,V,N,sunlight,skylight,visibility,footprint);
    if (water.bed.w>0. && swash.x>0.) swashFoam(breaker,residual,contact);
#ifdef AZURE_OCEAN_INTERFACE
    bool underside = leavingWater();
    if (underside) {
        vec3 lower = lowerInterface(V,N,L,sunlight,visibility,distanceMeters);
        color = vec4(shadeFoam(lower,N,L,sunlight*.48,skylight*.62,visibility,
                              breaker,residual,heightNorm,trough,vec2(0.)),1.);
        return;
    }
    body = upperTransmission(V,N,distanceMeters,body,shore.opaqueGap,wide);
#endif
    vec3 radiance=mix(body,sky,fresnel)+transmitted*(1.-fresnel)+sunlight*(glint/(1.+glint*.13))*visibility;
    radiance=shadeFoam(radiance,N,L,sunlight,skylight,visibility,breaker,residual,heightNorm,trough,contact);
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
    if (water.bed.w>0. && swash.x>0. && swash.z<1.) {
        // The draw already passed opaque depth. Reuse the underlying sand
        // color and its shadows instead of showing a second moving water patch.
        vec2 sampleData=imageLoad(opaqueDepth,ivec2(gl_FragCoord.xy)).rg;
        if(sampleData.r<1. && sampleData.r>gl_FragCoord.z){
            vec3 sand=unpackUnorm4x8(floatBitsToUint(sampleData.g)).rgb;
            sand/=max(1.-sand,vec3(.004));
            float wet=swash.w;
            // Thin water in the grains darkens the diffuse return and narrows
            // the specular lobe. Its influence vanishes at the high-water mark.
            float roughness=mix(.59,.20,wet);
            float spec=ggxSun(nh,nv,nl,vh,roughness);
            vec3 film=sky*(.048+.31*fresnel)+sunlight*visibility*min(spec,.09);
            vec3 damp=attenuateBedSpecular(sand, wet)*(1.-.46*wet)+film*wet;
            radiance=mix(radiance,damp,swash.x*(1.-swash.z));
        }
    }
    color=vec4(radiance,1.);
}

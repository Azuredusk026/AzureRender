#include "features/water/transport.glsl"

layout(location=1) out vec4 firstCrossing;
layout(binding=11) uniform sampler2D lensSide;

// Grid indices follow +X then +Z, clockwise when seen from the air in
// this viewport. The rasterizer clips before testing the signed area.
// Derivatives of extrapolated domain coordinates can flip at a grazing
// silhouette where a helper invocation lies behind the camera.
bool leavingWater() {
    // Closely spaced folds can land in the same depth bin at the horizon.
    // A ray starting clearly on one side can only cross toward the other.
    // Right at the meniscus the actual clipped triangles have finer detail.
    vec2 at = (gl_FragCoord.xy/8.+.5)/vec2(textureSize(lensSide,0));
    float side = textureLod(lensSide,at,0.).x;
    return abs(side)<.035 ? !gl_FrontFacing : side<0.;
}

// Query the first visible opaque layer without sampling the water target.
// Reject a silhouette when the recovered point is too far from this ray.
vec4 interfaceHit(vec3 dir, float limit) {
    float t = .055;
    for (int i=0; i<11 && t<limit; ++i) {
        vec4 clip = p.vp * vec4(position+t*dir,1.);
        if (clip.w<=0.) break;
        vec3 ndc = clip.xyz/clip.w;
        if (any(greaterThanEqual(abs(ndc.xy),vec2(1.))) || ndc.z<0.) break;
        ivec2 pixel = clamp(ivec2((ndc.xy*.5+.5)*water.wind.zw),ivec2(0),imageSize(opaqueDepth)-1);
        vec2 data = imageLoad(opaqueDepth,pixel).rg;
        if (data.x<1.) {
            vec3 diff = opaqueHit(pixel,data.x)-position;
            float along = dot(diff,dir);
            float gap = length(diff-dir*along);
            if (along>.005 && along<limit && gap < .018+.10*along) {
                vec3 encoded = unpackUnorm4x8(floatBitsToUint(data.y)).rgb;
                return vec4(encoded/max(1.-encoded,vec3(.004)),along);
            }
            if (data.x<ndc.z && along>.02 && along<t) {
                t = mix(t,along,.85);
                continue;
            }
        }
        t = t*1.72+.045;
    }
    return vec4(0.);
}

vec3 throughWindow(vec3 dir,vec3 sunlight,float visibility,vec3 sun) {
    dir = normalize(vec3(dir.x,max(.002,dir.y),dir.z));
    vec3 clear = p.sun.w>.5 ? textureLod(skyView,skyUV(dir),0.).rgb :
        mix(vec3(.26,.38,.45),vec3(.07,.22,.48),dir.y);
    vec3 atCloud = position + dir*(max(1.,water.cloud.x-position.y)/dir.y);
    float cover = 1.-cloudVisibility(atCloud.xz-water.cloudProjection.yz);
    vec3 sky = mix(clear,vec3(.31,.37,.46),cover*.7);
    if (water.cloudProjection.x>.5) {
        vec4 clip = water.cloudVP * vec4(atCloud,1.);
        vec2 uv = clip.xy/max(.01,clip.w)*.5+.5;
        float edge = min(min(uv.x,uv.y),min(1.-uv.x,1.-uv.y));
        if (clip.w>0. && edge>0.) {
            vec4 clouds = textureLod(priorClouds,uv,0.);
            sky = mix(sky,clear*clouds.a+clouds.rgb,smoothstep(0.,.12,edge));
        }
    }
    float separation = max(0.,1.-dot(dir,sun));
    vec3 halo = sunlight * visibility * (7.*exp(-4200.*separation)+.28*exp(-90.*separation));
    return sky + halo;
}

float interfaceMass(vec3 ray,float path) {
    return segmentMass(position,ray,path,water.layer.xy,water.region,water.radii.xyz);
}
vec3 interfaceAmbient(vec3 ray) {
    return waterAmbient(water.indirectAndRange.rgb,p.eye.w-position.y,ray.y,water.extinctionAndIor.rgb);
}
vec3 upperTransmission(vec3 V,vec3 N,float d) {
    float range = water.indirectAndRange.a;
    float eta = 1./water.extinctionAndIor.a;
    vec3 ray = refract(-V,N,eta);
    vec4 hit = d<38. ? interfaceHit(ray,min(32.,range)) : vec4(0.);
    float path = hit.w>0. ? hit.w : min(range,max(.0,water.optics.y+position.y-p.eye.w)/max(.1,-ray.y));
    float mass = interfaceMass(ray,path);
    firstCrossing = vec4(-min(d,65000.),min(mass,65000.),0.,step(.001,hit.w));
    vec3 T = directTransmission(water.extinctionAndIor.rgb,mass);
    return transportSegment(hit.rgb,T,interfaceAmbient(ray)) * eta*eta;
}

vec3 lowerInterface(vec3 V,vec3 N,vec3 sun,vec3 sunlight,float visibility,float d) {
    // Refraction from the optically denser side. Only a transmitted ray
    // sees the sky. The reflected ray always stays inside this medium.
    vec3 towardEye = -N;
    towardEye = normalize(towardEye + V*max(0.,.02-dot(towardEye,V)));
    float ior = water.extinctionAndIor.a;
    float f = dielectric(clamp(dot(towardEye,V),0.,1.),ior);
    vec3 through = refract(-V,towardEye,ior);
    vec3 reflected = reflect(-V,towardEye);
    vec3 bottom = interfaceAmbient(reflected);
    vec4 bounce = f>.1 && d<30. ? interfaceHit(reflected,18.) : vec4(0.);
    if (bounce.w>0.) bottom = transportSegment(bounce.rgb,
        directTransmission(water.extinctionAndIor.rgb,interfaceMass(reflected,bounce.w)),bottom);
    bool tir = dot(through,through)<.5;
    vec3 window = vec3(0.);
    vec4 air = vec4(0.);
    if (!tir) {
        window = throughWindow(through,sunlight,visibility,sun);
        if (d<24.) air = interfaceHit(through,12.);
        if (air.w>0.) window = air.rgb;
        // L/n^2 is invariant across a lossless refractive boundary.
        window *= ior*ior;
    }
    firstCrossing = vec4(min(d,65000.),0.,float(tir),step(.001,max(air.w,bounce.w)));
    return mix(window,bottom,f);
}

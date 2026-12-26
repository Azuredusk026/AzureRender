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
// The error bound starts at the projected pixel footprint. Keep a soft
// candidate while refining its distance instead of widening thin silhouettes.
vec4 interfaceHit(vec3 dir, float limit, float start, out float confidence) {
    float t = start;
    float pixelSize = 2.*length(water.invViewProjection[1].xyz)/water.wind.w;
    float path = 0.;
    uint packed = 0u;
    confidence = 0.;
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
            if (along>.00005 && along<limit) {
                float gap = length(diff-dir*along);
                float tolerance = .003 + 1.48*min(.018,clip.w*pixelSize)
                                + along*(.016+.077*smoothstep(1.65,6.,along));
                float weight = 1.-smoothstep(.5,1.7,gap/tolerance);
                bool refine = weight>confidence;
                if (refine) {
                    confidence = weight;
                    packed = floatBitsToUint(data.y);
                    path = along;
                    if (weight>=.96) break;
                }
                if (refine || (data.x<ndc.z && along<t)) {
                    t = mix(t,along,.86);
                    continue;
                }
            }
        }
        t = t*1.72+.045;
    }
    vec3 encoded = unpackUnorm4x8(packed).rgb;
    return vec4(encoded/max(1.-encoded,vec3(.004)),path);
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
vec3 upperTransmission(vec3 V,vec3 N,float d,vec3 openWater,float opaqueGap,float slopeWidth) {
    float range = water.indirectAndRange.a;
    float eta = 1./water.extinctionAndIor.a;
    vec3 ray = refract(-V,N,eta);
    // Start inside the visible gap even at a subpixel waterline.
    float confidence = 0.;
    vec4 hit = vec4(0.);
    if (d<38.) hit = interfaceHit(ray,min(32.,range),min(.055,.30*opaqueGap),confidence);
    float path = hit.w>0. ? hit.w : min(range,max(.0,water.optics.y+position.y-p.eye.w)/max(.1,-ray.y));
    float mass = interfaceMass(ray,path);
    firstCrossing = vec4(-min(d,65000.),min(mass,65000.),0.,confidence);
    // The open-water solution already includes the sky, crest and body
    // scattering for this view. A missing screen sample is not a black bed.
    if (hit.w<=0.) return openWater;
    vec3 T = directTransmission(water.extinctionAndIor.rgb,mass);
    vec3 solid = transportSegment(hit.rgb,T,interfaceAmbient(ray)) * eta*eta;
    // Match the offshore return when the bottom falls outside the screen
    // trace or when the water column has extinguished the object.
    float visibility = (1.-smoothstep(26.,38.,d))*(1.-smoothstep(.66,1.,path/min(32.,range)));
    // For a rough facet a change of normal rotates the transmitted ray
    // by (1 - eta*cosI/cosT) times that angle in the plane of incidence.
    // A single depth tap cannot resolve a broad footprint. Keep the
    // contact line sharp and blend back to the integrated water colour.
    float cosI = max(0.,dot(V,N));
    float cosT = max(.01,-dot(ray,N));
    float radius = path*slopeWidth*abs(1.-eta*cosI/cosT);
    const float resolvedRadius = .015;
    float coherence = inversesqrt(1.+radius*radius/(resolvedRadius*resolvedRadius));
    visibility *= coherence*smoothstep(0.,.12,cosI);
    return mix(openWater,solid,confidence*visibility*smoothstep(.07,.78,max(T.b,max(T.r,T.g))));
}

vec3 lowerInterface(vec3 V,vec3 N,vec3 sun,vec3 sunlight,float visibility,float d) {
    // Preserve individual facets at the waterline. Deeper views can use a
    // calmer optical normal for both rays without moving the first crossing.
    if (water.layer.z < 1.) {
        float depth = position.y - p.eye.y;
        N.xz *= mix(1.,water.layer.z,smoothstep(.55,4.,depth));
        N = normalize(N);
    }
    // Refraction from the optically denser side. Only a transmitted ray
    // sees the sky. The reflected ray always stays inside this medium.
    vec3 towardEye = -N;
    towardEye = normalize(towardEye + V*max(0.,.02-dot(towardEye,V)));
    float ior = water.extinctionAndIor.a;
    float f = dielectric(clamp(dot(towardEye,V),0.,1.),ior);
    vec3 through = refract(-V,towardEye,ior);
    vec3 reflected = reflect(-V,towardEye);
    vec3 bottom = interfaceAmbient(reflected);
    float bounceWeight = 0.;
    vec4 bounce = vec4(0.);
    if (f>.1 && d<30.) bounce = interfaceHit(reflected,18.,.055,bounceWeight);
    if (bounce.w>0.) bottom = mix(bottom,transportSegment(bounce.rgb,
        directTransmission(water.extinctionAndIor.rgb,interfaceMass(reflected,bounce.w)),bottom),bounceWeight);
    bool tir = dot(through,through)<.5;
    vec3 window = vec3(0.);
    float airWeight = 0.;
    if (!tir) {
        window = throughWindow(through,sunlight,visibility,sun);
        if (d<24.) {
            vec4 air = interfaceHit(through,12.,.055,airWeight);
            window = mix(window,air.rgb,airWeight);
        }
        // L/n^2 is invariant across a lossless refractive boundary.
        window *= ior*ior;
    }
    firstCrossing = vec4(min(d,65000.),0.,float(tir),max(airWeight,bounceWeight));
    return mix(window,bottom,f);
}

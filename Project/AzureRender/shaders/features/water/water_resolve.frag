#version 450
#extension GL_GOOGLE_include_directive : require
#include "medium.glsl"
#include "medium_light.glsl"
layout(binding=8) uniform sampler2D wideField;
layout(std430,binding=9) readonly buffer Noise { uint rank[4096]; } blue;
layout(binding=10) uniform sampler2D sceneDepth;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 outColor;
layout(binding=1) uniform sampler2D endpoints;
layout(binding=2) uniform sampler2D scattering;
layout(push_constant) uniform Resolve { uint scale; } pass;

vec3 reconstruct(ivec2 pixel,float guide) {
    if (pass.scale==0u || guide==0.) return vec3(0.);
    if (pass.scale==1u) return texelFetch(scattering,pixel,0).rgb;
    ivec2 halfSize = textureSize(scattering,0);
    vec2 samplePos = (vec2(pixel)-vec2(0.,1.))*.5;
    ivec2 centre = ivec2(floor(samplePos+.5));
    float sum = 0.;
    vec3 lit = vec3(0.);
    float range = .045+.036*abs(guide);
    for (int y=-1;y<=1;++y)
        for (int x=-1;x<=1;++x) {
            ivec2 q = clamp(centre+ivec2(x,y),ivec2(0),halfSize-1);
            vec4 value = texelFetch(scattering,q,0);
            vec2 offset = vec2(q)-samplePos;
            float delta = (value.a-guide)/range;
            float weight = guide*value.a>0. ? exp2(-1.2*dot(offset,offset)-delta*delta) : 0.;
            lit += value.rgb*weight;
            sum += weight;
        }
    return lit/max(sum,.00001);
}

// A wide, threshold-free low-pass. The scene stays linear HDR. Only the
// screen-like halo uses bounded radiance, leaving highlights intact.
vec3 halo(vec2 coord) {
    vec2 scale = vec2(textureSize(wideField,0));
    vec2 centre = coord*medium.viewport.xy/(8.*scale);
    vec4 sum = textureLod(wideField,centre,0.)*4.;
    for (int i=0;i<12;++i) {
        float angle = 2.399963*float(i);
        float radius = .85+.46*float(i);
        vec2 tap = centre+radius*vec2(cos(angle),sin(angle))/scale;
        sum += textureLod(wideField,tap,0.)*(1.-.04*float(i));
    }
    return sum.rgb/max(.001,sum.a);
}

vec3 defocus(vec4 centre) {
    float blur = medium.lens.y*min(1.,abs(1.-medium.lens.z/max(.04,abs(centre.a))));
    if (blur<.5) return centre.rgb;
    vec3 sum = centre.rgb*2.;
    float weights = 2.;
    for (int i=0;i<8;++i) {
        float a = 2.399963*float(i);
        vec2 offset = blur*sqrt((float(i)+.5)/8.)*vec2(cos(a),sin(a));
        vec4 q = textureLod(endpoints,uv+offset/medium.viewport.xy,0.);
        float weight = q.a*centre.a>0. ? 1.-smoothstep(.08,.3,abs(q.a/centre.a-1.)) : 0.;
        sum += q.rgb*weight;
        weights += weight;
    }
    return sum/weights;
}

float receiverFlux(vec3 position,vec3 dir,vec4 pixel) {
    vec3 dx = dFdx(position);
    vec3 dy = dFdy(position);
    if (medium.caustic.x<=0. || pixel.a<=0. || pixel.a>=.999*medium.absorption.a) return 0.;
    vec3 n = cross(dx,dy);
    n *= inversesqrt(max(1e-18,dot(n,n)));
    if (dot(n,dir)>0.) n = -n;
    vec3 sun = waterSun();
    float h = max(0.,medium.eye.w-position.y)/max(.01,sun.y);
    float incidence = smoothstep(.0,.65,dot(n,sun));
    float mask = solarVisibility(position+.025*n)*cloudVisibility(position.xz+h*sun.xz);
    return (focusedFlux(position)-1.)*incidence*mask*medium.caustic.x;
}

void main() {
    vec4 pixel = texelFetch(endpoints,ivec2(gl_FragCoord.xy),0);
    if (medium.ambient.w>0. && medium.ambient.w<5.) {
        outColor = vec4(pixel.rgb,1.);
        return;
    }
    vec3 light = reconstruct(ivec2(gl_FragCoord.xy),pixel.a);
    if (medium.ambient.w==5.) {
        outColor = vec4(light,1.);
        return;
    }
    if (medium.ambient.w==7.) {
        outColor = vec4(0.,0.,0.,1.);
        return;
    }
    vec3 origin,dir;
    viewRay(uv,origin,dir);
    float d = abs(pixel.a);
    // The half-float path guide is accurate enough for attenuation, but
    // differentiating it quantizes normals on sloping receiver surfaces.
    vec3 p = atDepth(uv,texelFetch(sceneDepth,ivec2(gl_FragCoord.xy),0).r);
    float flux = receiverFlux(p,dir,pixel);
    if (medium.ambient.w==6.) {
        outColor = vec4(max(0.,flux),.14*max(0.,flux),max(0.,-flux),1.);
        return;
    }
    if (pixel.a==0.) discard;
    vec3 T = transmission(opticalLength(origin,dir,d));
    vec3 surface = defocus(pixel);
    if (medium.caustic.x>0. && flux!=0.) {
        vec3 sun = waterSun();
        float h = max(0.,medium.eye.w-p.y)/max(.01,sun.y);
        vec3 energy = incidentSun()*transmission(opticalLength(p,sun,h));
        // Bound modulation by the available direct light. Exclude hot
        // emitters and keep contact shadows black.
        float hot = max(surface.r,max(surface.g,surface.b));
        vec3 lit = min(surface,.37*energy)*min(vec3(1.),energy);
        surface += lit*clamp(flux,-.52,3.6)*(1.-smoothstep(1.5,4.,hot));
    }
    vec3 color = transportSegment(surface,T,indirectLight(origin,dir))+light;
    float wet = smoothstep(.0,.9,d);
    if (medium.lens.x>0.) {
        vec3 low = halo(uv);
        color += wet*medium.lens.x*(low/(1.+low))*(1.-clamp(color,0.,1.));
    }
    vec2 q = uv*2.-1.;
    color *= 1.-medium.lens.w*wet*smoothstep(.14,2.,dot(q,q));
    if (medium.lens.x>0. || medium.lens.w>0.) {
        ivec2 id = ivec2(gl_FragCoord.xy)&63;
        float noise = (float(blue.rank[id.x+64*id.y])+.5)/4096.-.5;
        color += noise*wet*(.0004+.006*sqrt(max(vec3(0.),min(color,vec3(1.)))));
    }
    outColor = vec4(max(color,vec3(0.)),1.);
}

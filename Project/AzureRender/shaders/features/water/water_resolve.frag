#version 450
#extension GL_GOOGLE_include_directive : require
#include "medium.glsl"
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
    if (pixel.a == 0.) discard;
    vec3 origin,dir;
    viewRay(uv,origin,dir);
    float d = abs(pixel.a);
    vec3 T = transmission(opticalLength(origin,dir,d));
    outColor = vec4(transportSegment(pixel.rgb,T,indirectLight(origin,dir))+light,1.);
}

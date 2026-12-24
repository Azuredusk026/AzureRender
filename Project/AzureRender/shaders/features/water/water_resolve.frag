#version 450
#extension GL_GOOGLE_include_directive : require
#include "medium.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 outColor;
layout(binding=1) uniform sampler2D endpoints;
layout(push_constant) uniform Resolve { uint scale; } pass;

void main() {
    vec4 pixel = texelFetch(endpoints,ivec2(gl_FragCoord.xy),0);
    if (medium.ambient.w>0.) {
        outColor = vec4(pixel.rgb,1.);
        return;
    }
    if (pixel.a == 0.) discard;
    vec3 origin,dir;
    viewRay(uv,origin,dir);
    float d = abs(pixel.a);
    vec3 T = transmission(opticalLength(origin,dir,d));
    outColor = vec4(transportSegment(pixel.rgb,T,indirectLight(origin,dir)),1.);
}

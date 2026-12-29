#version 450
#if defined(AZURE_SURFACE_RADIANCE_PROBE)
#define AZURE_SELECTION_SET 0
#else
#define AZURE_SELECTION_SET 1
#endif
layout(set=AZURE_SELECTION_SET,binding=44) uniform sampler2D sourceDepth;
layout(set=AZURE_SELECTION_SET,binding=43,std430) buffer Selection {uint flags;} selection;
void main(){
    float depth=texelFetch(sourceDepth,ivec2(gl_FragCoord.xy),0).r;
    bool safe=!isnan(depth)&&!isinf(depth)&&depth>=1.17549435e-38&&depth<=1;
    if(!safe&&!gl_HelperInvocation)atomicOr(selection.flags,9u);
    gl_FragDepth=safe?depth:1;
}

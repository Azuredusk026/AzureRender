#version 450
#extension GL_GOOGLE_include_directive : require
#define A_GPU 1
#define A_GLSL 1
#include "third_party/fsr1/ffx_a.h"
#define FSR_EASU_F 1
#include "third_party/fsr1/ffx_fsr1.h"

layout(binding=0) uniform sampler2D linearSource;
layout(location=0) out vec4 outputColor;
layout(push_constant) uniform UpscaleParameters { vec4 options; } upscale;

// EASU and RCAS operate on perceptual RGB. The grade target is linear SDR.
AF4 FsrEasuRF(AF2 p) { return sqrt(clamp(textureGather(linearSource,p,0),0.0,1.0)); }
AF4 FsrEasuGF(AF2 p) { return sqrt(clamp(textureGather(linearSource,p,1),0.0,1.0)); }
AF4 FsrEasuBF(AF2 p) { return sqrt(clamp(textureGather(linearSource,p,2),0.0,1.0)); }

void main() {
    vec2 source = vec2(textureSize(linearSource,0));
    uvec4 c0, c1, c2, c3;
    FsrEasuCon(c0,c1,c2,c3,source.x,source.y,source.x,source.y,upscale.options.x,upscale.options.y);
    vec3 color;
    FsrEasuF(color,uvec2(gl_FragCoord.xy),c0,c1,c2,c3);
    outputColor = vec4(clamp(color,0.0,1.0),1.0);
}

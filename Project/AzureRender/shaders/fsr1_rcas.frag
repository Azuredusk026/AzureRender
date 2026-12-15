#version 450
#extension GL_GOOGLE_include_directive : require
#define A_GPU 1
#define A_GLSL 1
#include "third_party/fsr1/ffx_a.h"
#define FSR_RCAS_F 1
#include "third_party/fsr1/ffx_fsr1.h"
#include "color_grading_lut.glsl"

layout(binding=0) uniform sampler2D perceptualSource;
layout(location=0) out vec4 outputColor;
layout(push_constant) uniform SharpenParameters { vec4 options; } sharpen;

AF4 FsrRcasLoadF(ASU2 p) {
    return texelFetch(perceptualSource,clamp(p,ivec2(0),textureSize(perceptualSource,0)-1),0);
}
void FsrRcasInputF(inout AF1 r,inout AF1 g,inout AF1 b) {}

void main() {
    uvec4 con;
    FsrRcasCon(con,sharpen.options.x);
    vec3 color;
    FsrRcasF(color.r,color.g,color.b,uvec2(gl_FragCoord.xy),con);
    color = clamp(color,0.0,1.0);
    color *= color;
    if (sharpen.options.y > 0.5) color = colorGradingLinearToSrgb(color);
    outputColor = vec4(color,1.0);
}

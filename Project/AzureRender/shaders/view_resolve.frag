#version 450
#extension GL_GOOGLE_include_directive : require
#include "color_grading_lut.glsl"
#include "lens_dispersion.glsl"
#include "display_transform.glsl"
#include "scene_grade.glsl"
#include "scene_display.glsl"
layout(binding=0) uniform sampler2D hdrSource;
layout(binding=1) uniform sampler2D lutSource;
layout(binding=2) uniform sampler2D displayMaskSource;
layout(binding=3) uniform sampler2D historyDisplayMask0;
layout(binding=4) uniform sampler2D historyDisplayMask1;
layout(location=0) in vec2 screenUv;
layout(location=0) out vec4 outputColor;
layout(push_constant) uniform OutputTransfer { vec4 grade; vec4 tintTransfer; vec4 lut; vec4 liftVignette; vec4 gammaVignette; vec4 vignetteExtra; vec4 balanceMixCurve; vec4 scene; } outputTransfer;
vec3 linearToSrgb(vec3 value) {
    return mix(value*12.92,1.055*pow(value,vec3(1.0/2.4))-0.055,greaterThan(value,vec3(0.0031308)));
}
void main() {
    vec3 original = texture(hdrSource, screenUv).rgb;
    vec3 value = original;
    value = disperseLens(hdrSource, screenUv, value, outputTransfer.vignetteExtra.yz,
                         vec2(outputTransfer.lut.w, outputTransfer.vignetteExtra.w));
    int mode = int(outputTransfer.balanceMixCurve.w);
    bool linear = (mode & 2) != 0;
    if (!linear) value *= exp2(outputTransfer.grade.x);
    float sceneWeight=outputTransfer.tintTransfer.w>.5?clamp(texture(displayMaskSource,screenUv).r,0,1):1;
    if(outputTransfer.tintTransfer.w>1.5)sceneWeight=clamp(outputTransfer.tintTransfer.w<2.5
        ?texture(historyDisplayMask0,screenUv).g:texture(historyDisplayMask1,screenUv).g,0,1);
    vec3 linearDisplay=clamp(linear ? original : value,0,1);
    if(sceneWeight<=0){outputColor=vec4(linearDisplay,1);return;}
    vec3 hdr = whiteBalanceCat02(value, outputTransfer.balanceMixCurve.xy);
    if (linear) {
        SceneGrade g = SceneGrade(outputTransfer.scene.yzw, outputTransfer.scene.x, outputTransfer.grade.z,
            outputTransfer.grade.x, outputTransfer.grade.y, outputTransfer.liftVignette.w,
            outputTransfer.gammaVignette.w, outputTransfer.vignetteExtra.x, outputTransfer.liftVignette.rgb,
            outputTransfer.gammaVignette.rgb, outputTransfer.tintTransfer.rgb);
        hdr = gradeSceneRadiance(hdr, screenUv, g);
        int tone = outputTransfer.grade.w > .5 ? 1 + (mode & 1) : 0;
        value = sceneDisplay(hdr, tone, lutSource, outputTransfer.lut.xyz, outputTransfer.balanceMixCurve.z);
        outputColor = vec4(sceneCoverage(original, value, sceneWeight), 1.);
        return;
    }
    if (outputTransfer.scene.x != 0.) hdr = adaptiveChroma(hdr, outputTransfer.scene.x);
    value = max(hdr, vec3(0));
    if(outputTransfer.grade.w > 0.5)
        value = (mode & 1) != 0 ? neutralDisplay(value)
            : clamp((value*(2.51*value+0.03))/(value*(2.43*value+0.59)+0.14),0.0,1.0);
    else value = clamp(value,0.0,1.0);
    value*=outputTransfer.tintTransfer.rgb;
    if(any(notEqual(outputTransfer.liftVignette.rgb,vec3(0.0))))
        value=clamp(value*(vec3(1.0)-outputTransfer.liftVignette.rgb)+outputTransfer.liftVignette.rgb,0.0,1.0);
    if(any(notEqual(outputTransfer.gammaVignette.rgb,vec3(1.0))))
        value=pow(max(value,vec3(0.0)),vec3(1.0)/max(outputTransfer.gammaVignette.rgb,vec3(0.05)));
    value=mix(vec3(dot(value,vec3(0.2126,0.7152,0.0722))),value,outputTransfer.grade.y);
    value=clamp((value-vec3(0.5))*outputTransfer.grade.z+vec3(0.5),0.0,1.0);
    if(outputTransfer.liftVignette.w>0.0){
        float dist=length((screenUv-vec2(0.5))*2.0);
        float vig=smoothstep(outputTransfer.gammaVignette.w,max(outputTransfer.vignetteExtra.x,outputTransfer.gammaVignette.w+1e-4),dist);
        value*=(1.0-vig*outputTransfer.liftVignette.w);
    }
    if (outputTransfer.lut.x > 1.5 && outputTransfer.balanceMixCurve.z > 0.0) {
        vec3 lut = sampleColorGradingLut(lutSource,hdr,outputTransfer.lut.x,outputTransfer.lut.y,outputTransfer.lut.z);
        value = mix(value, lut, outputTransfer.balanceMixCurve.z);
    }
    if(sceneWeight<1)value=mix(linearDisplay,value,sceneWeight);
    outputColor=vec4(value,1.0);
}

#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_grade.glsl"
#include "color_grading_lut.glsl"
#include "display_transform.glsl"
#include "scene_display.glsl"
#include "lens_dispersion.glsl"
#include "bloom_extract.glsl"

layout(location=0) in vec2 screenUv;
layout(location=0) out vec4 outputColor;
layout(binding=3) uniform sampler2D sceneColor;
layout(binding=5) uniform sampler2D sceneLut;
layout(binding=6) uniform sampler2D displayMask;
layout(binding=7) uniform sampler2D previousMask;
layout(binding=8) uniform sampler2D nextMask;
layout(binding=9) uniform sampler2D bloomPyramid;
layout(push_constant) uniform SceneTransfer {
    vec4 tintVibrance;
    vec4 contrastExposureSaturationMask;
    vec4 liftVignette;
    vec4 gammaInner;
    vec4 gainOuter;
    vec4 dispersionJitter;
    vec4 balanceThresholdKnee;
    vec4 glow;
} inputGrade;

vec3 incidentGlow(vec2 uv, float levels, float scatter) {
    vec2 source = vec2(textureSize(sceneColor, 0));
    if (levels < .5) {
        // Separable triangular weights, evaluated as a single 3 by 3
        // footprint on devices without a floating-point storage pyramid.
        vec3 sum = vec3(0);
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                vec3 sampleRgb = texture(sceneColor, uv + vec2(x,y) / source).rgb;
                float weight = float((2 - abs(x)) * (2 - abs(y)));
                sum += weight * extractBloom(sampleRgb, inputGrade.balanceThresholdKnee.z, inputGrade.balanceThresholdKnee.w);
            }
        }
        return sum * .0625;
    }
    vec2 tap = uv * source / (2.0 * vec2(textureSize(bloomPyramid, 0)));
    int level = int(levels) - 1;
    vec3 glow = textureLod(bloomPyramid, tap, float(level)).rgb;
    while (level > 0) {
        --level;
        glow = mix(textureLod(bloomPyramid, tap, float(level)).rgb, glow, scatter);
    }
    return glow;
}

void main() {
    vec4 control = inputGrade.contrastExposureSaturationMask;
    float weight = 1.0;
    if (control.w > .5) weight = control.w < 1.5 ? texture(displayMask, screenUv).r :
        (control.w < 2.5 ? texture(previousMask, screenUv).g : texture(nextMask, screenUv).g);
    vec3 original = texture(sceneColor, screenUv).rgb;
    vec3 hdr = disperseLens(sceneColor, screenUv, original, inputGrade.dispersionJitter.xy, inputGrade.dispersionJitter.zw);
    int flags = int(inputGrade.glow.y);
    if (inputGrade.glow.x > 0.0)
        hdr += incidentGlow(screenUv, float(flags & 7), inputGrade.glow.z) * inputGrade.glow.x;
    SceneGrade grade = SceneGrade(inputGrade.tintVibrance.rgb, inputGrade.tintVibrance.w, control.x,
        control.y, control.z, inputGrade.liftVignette.w, inputGrade.gammaInner.w, inputGrade.gainOuter.w,
        inputGrade.liftVignette.rgb, inputGrade.gammaInner.rgb, inputGrade.gainOuter.rgb);
    vec3 graded = gradeSceneRadiance(whiteBalanceCat02(hdr, inputGrade.balanceThresholdKnee.xy), screenUv, grade);
    vec3 lutInfo = vec3(float(textureSize(sceneLut, 0).y), inputGrade.glow.w, float((flags >> 5) & 1));
    float blend = float((flags >> 6) & 255) / 255.;
    vec3 display = sceneDisplay(graded, (flags >> 3) & 3, sceneLut, lutInfo, blend);
    outputColor = vec4(sceneCoverage(original, display, weight), 1.0);
}

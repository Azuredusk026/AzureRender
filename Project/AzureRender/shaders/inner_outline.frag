#version 450
#extension GL_GOOGLE_include_directive : require
#include "color_grading_lut.glsl"
#include "lens_dispersion.glsl"
#include "display_transform.glsl"
#include "bloom_extract.glsl"

layout(binding = 0) uniform sampler2D normalTexture;
layout(binding = 1) uniform sampler2D depthTexture;
layout(binding = 2) uniform sampler2D shadowTexture;
layout(binding = 3) uniform sampler2D sceneColorTexture;
layout(binding = 5) uniform sampler2D colorGradingLutTexture;
layout(binding=6) uniform sampler2D displayMaskTexture;
layout(binding=7) uniform sampler2D historyDisplayMask0;
layout(binding=8) uniform sampler2D historyDisplayMask1;
layout(binding=9) uniform sampler2D bloomPyramid;
layout(constant_id=0) const bool extendedBloom = false;
layout(std140,binding=4) uniform GroundGrid {
    mat4 viewProjection;
    vec4 minorColor,majorColor,xAxis,zAxis,options;
} grid;

layout(push_constant) uniform OutlineParameters {
    float strength;
    float depthThreshold;
    float normalThreshold;
    float diagnosticView;
    float exposureEv;
    uint gradeFlags;
    float bloomStrength;
    uint sourceJitterPixels;
    vec4 outlineColor;
    vec4 gradeParameters;
    vec4 gradeTint;
    vec3 sampling;
    uint lensDispersion;
    vec4 colorGradingLut;
    uvec4 liftGammaVignette;
} outline;

layout(location = 0) in vec2 screenUv;
layout(location = 0) out vec4 outputColor;

vec3 acesFitted(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp(
        (color * (a * color + b))
            / (color * (c * color + d) + e),
        0.0,
        1.0);
}

float linearDepth(float z) {
    return outline.sampling.y*outline.sampling.z / max(outline.sampling.z-z*(outline.sampling.z-outline.sampling.y),.00001);
}

// The screen attachment has a nearest, clamp-to-edge sampler. Cover every
// texel within a three-step diamond so thin emitters have no detached lobes.
vec3 filterBloom(vec2 uv, vec3 center, float threshold) {
    float knee = float((uint(outline.sampling.x) >> 8u) & 255u) / 255.0;
    vec3 sum = 8.0 * extractBloom(center, threshold, knee);
    float spread = (outline.gradeFlags & 64u) == 0u ? 0.6 :
                   float((outline.gradeFlags >> 8u) & 255u) / 255.0;
    float total = 8.0;
    const ivec2 taps[6] = ivec2[](
        ivec2(1, 0), ivec2(1, 1), ivec2(2, 0),
        ivec2(2, 1), ivec2(1, 2), ivec2(3, 0));
    const float weights[6] = float[](6.0, 5.0, 3.0, 2.0, 2.0, 1.0);
    vec2 texel = 1.0 / vec2(textureSize(sceneColorTexture, 0));
    for (int i = 0; i < 6; ++i) {
        vec2 p = vec2(taps[i]);
        vec2 q = vec2(-p.y, p.x);
        vec3 ring = extractBloom(texture(sceneColorTexture, uv + p * texel).rgb, threshold, knee)
                  + extractBloom(texture(sceneColorTexture, uv - p * texel).rgb, threshold, knee)
                  + extractBloom(texture(sceneColorTexture, uv + q * texel).rgb, threshold, knee)
                  + extractBloom(texture(sceneColorTexture, uv - q * texel).rgb, threshold, knee);
        // Vary the falloff, not nearest-sampler offsets. Thin highlights stay connected.
        float weight = weights[i] * max(0.0, 1.0 + (spread - 0.6) * (dot(p, p) - 2.0) * 0.45);
        sum += ring * weight;
        total += 4.0 * weight;
    }
    return sum / total;
}
vec3 pyramidBloom(vec2 screenUv, uint levels) {
    vec2 source = vec2(textureSize(sceneColorTexture, 0));
    vec2 padded = 2.0 * vec2(textureSize(bloomPyramid, 0));
    vec2 uv = screenUv * (source / padded);
    // Accumulate from coarse to fine. A constant bright field keeps
    // unit gain regardless of level count and spread.
    float spread = float((outline.gradeFlags >> 8u) & 255u) * (1.0 / 255.0);
    int level = int(levels) - 1;
    vec3 value = textureLod(bloomPyramid, uv, float(level)).rgb;
    while (level > 0) {
        --level;
        value = mix(textureLod(bloomPyramid, uv, float(level)).rgb, value, spread);
    }
    return value;
}

vec4 shadePixel(vec2 screenUv) {
    ivec2 textureExtent = textureSize(normalTexture, 0);
    vec2 texelSize = 1.0 / vec2(textureExtent);
    vec4 centerSample = texture(normalTexture, screenUv);
    int diagnosticView = int(floor(outline.diagnosticView + 0.5));
    if (diagnosticView == 1) {
        vec3 normalColor = centerSample.a < 0.01
            ? vec3(0.018, 0.024, 0.040)
            : centerSample.rgb;
        return vec4(normalColor, 1.0);

    }
    if (diagnosticView == 3) {
        float shadowDepth = texture(shadowTexture, screenUv).r;
        float readableDepth = pow(clamp(shadowDepth, 0.0, 1.0), 4.0);
        return vec4(vec3(readableDepth), 1.0);

    }
    if (diagnosticView == 4) {
        float depth = texture(depthTexture, screenUv).r;
        float readableDepth = centerSample.a < 0.01
            ? 0.0
            : 1.0 - pow(clamp(depth, 0.0, 1.0), 32.0);
        return vec4(vec3(readableDepth), 1.0);

    }
    float edge = 0.0;
    if (centerSample.a >= 0.01 && outline.strength > 0.0) {
        vec3 centerNormal = normalize(centerSample.xyz * 2.0 - 1.0);
        float centerDepth = linearDepth(texture(depthTexture, screenUv).r);
    const ivec2 offsets[8] = ivec2[](
        ivec2(-1, 0),
        ivec2(1, 0),
        ivec2(0, -1),
        ivec2(0, 1),
        ivec2(-1, -1),
        ivec2(1, -1),
        ivec2(-1, 1),
        ivec2(1, 1));
        float maximumDepthDifference = 0.0;
        float maximumNormalDifference = 0.0;
        for (int index = 0; index < 8; ++index) {
            vec2 sampleUv = clamp(
                screenUv + vec2(offsets[index]) * texelSize,
                texelSize * 0.5,
                vec2(1.0) - texelSize * 0.5);
            vec4 neighbourSample = texture(normalTexture, sampleUv);
            if (neighbourSample.a < 0.01) {
                continue;
            }
            float participation = min(centerSample.a, neighbourSample.a);
            vec3 neighbourNormal =
                normalize(neighbourSample.xyz * 2.0 - 1.0);
            float neighbourDepth = linearDepth(texture(depthTexture, sampleUv).r);
            maximumDepthDifference = max(
                maximumDepthDifference,
                abs(centerDepth - neighbourDepth) / max(centerDepth,.001) * 100.0
                    * participation);
            maximumNormalDifference = max(
                maximumNormalDifference,
                (1.0 - max(dot(centerNormal, neighbourNormal), 0.0))
                    * participation);
        }
        float depthEdge = smoothstep(
            outline.depthThreshold,
            outline.depthThreshold + 0.28,
            maximumDepthDifference);
        float normalEdge = smoothstep(
            outline.normalThreshold,
            outline.normalThreshold + 0.22,
            maximumNormalDifference);
        edge = clamp(max(depthEdge, normalEdge) * outline.strength, 0.0, 1.0);
    }
    if (diagnosticView == 2) {
        vec3 background = vec3(0.018, 0.024, 0.040);
        vec3 edgeColor = vec3(0.35, 0.86, 1.0);
        return vec4(mix(background, edgeColor, edge), 1.0);
    } else {
        vec3 hdrColor = texture(sceneColorTexture, screenUv).rgb;
        bool bloomIsolation = (outline.gradeFlags & 2u) != 0u;
        if (outline.diagnosticView < 0.5 && !bloomIsolation)
            hdrColor = disperseLens(sceneColorTexture, screenUv, hdrColor,
                unpackHalf2x16(outline.lensDispersion), unpackHalf2x16(outline.sourceJitterPixels));
        vec3 bloom = vec3(0.0);
        if (outline.bloomStrength > 0.0 || bloomIsolation) {
            uint levels = (outline.gradeFlags >> 2u) & 7u;
            bloom = (extendedBloom && levels > 0u ? pyramidBloom(screenUv, levels)
                     : filterBloom(screenUv, hdrColor, outline.gradeParameters.z)) * outline.bloomStrength;
        }
        if (bloomIsolation) {
            vec3 bloomDisplay = clamp(bloom * 4.0, vec3(0.0), vec3(1.0));
            return vec4(bloomDisplay, 1.0);

        }
        hdrColor += bloom;
        hdrColor = mix(hdrColor, outline.outlineColor.rgb, edge);
        hdrColor *= exp2(outline.exposureEv);
        float sceneWeight=outline.gradeParameters.w>.5?clamp(texture(displayMaskTexture,screenUv).r,0,1):1;
        if(outline.gradeParameters.w>1.5)sceneWeight=clamp(outline.gradeParameters.w<2.5
            ?texture(historyDisplayMask0,screenUv).g:texture(historyDisplayMask1,screenUv).g,0,1);
        vec3 linearDisplay=clamp(hdrColor,0,1);
        if(sceneWeight<=0)return vec4(linearDisplay,1);
        vec2 balance = vec2(bitfieldExtract(int(outline.gradeFlags), 16, 8),
                            bitfieldExtract(int(outline.gradeFlags), 24, 8));
        hdrColor = balanceDisplayWhite(hdrColor, balance);
        vec3 displayLinear = (outline.gradeFlags & 1u) != 0u
            ? ((outline.gradeFlags & 32u) != 0u ? neutralDisplay(hdrColor) : acesFitted(hdrColor))
            : clamp(hdrColor, 0.0, 1.0);
        displayLinear *= outline.gradeTint.rgb;
        vec2 lgR = unpackHalf2x16(outline.liftGammaVignette.x);
        vec2 lgG = unpackHalf2x16(outline.liftGammaVignette.y);
        vec2 lgB = unpackHalf2x16(outline.liftGammaVignette.z);
        vec3 gradeLift = vec3(lgR.x, lgG.x, lgB.x);
        vec3 gradeGamma = vec3(lgR.y, lgG.y, lgB.y);
        if (any(notEqual(gradeLift, vec3(0.0)))) {
            displayLinear = clamp(displayLinear * (vec3(1.0) - gradeLift) + gradeLift, 0.0, 1.0);
        }
        if (any(notEqual(gradeGamma, vec3(1.0)))) {
            displayLinear = pow(max(displayLinear, vec3(0.0)), vec3(1.0) / max(gradeGamma, vec3(0.05)));
        }
        float luminance = dot(
            displayLinear,
            vec3(0.2126, 0.7152, 0.0722));
        displayLinear = mix(
            vec3(luminance),
            displayLinear,
            outline.gradeParameters.x);
        displayLinear = (displayLinear - vec3(0.5))
            * outline.gradeParameters.y + vec3(0.5);
        displayLinear = clamp(displayLinear, vec3(0.0), vec3(1.0));
        float vignetteStrength = outline.outlineColor.w;
        if (vignetteStrength > 0.0) {
            float vignetteInner = outline.gradeTint.w;
            float vignetteOuter = uintBitsToFloat(outline.liftGammaVignette.w);
            float dist = length((screenUv - vec2(0.5)) * 2.0);
            float vig = smoothstep(vignetteInner, max(vignetteOuter, vignetteInner + 1e-4), dist);
            displayLinear *= (1.0 - vig * vignetteStrength);
        }
        // A baked display LUT already contains its own tone curve and grade.
        float blend = 1.0 - float((uint(outline.sampling.x) >> 16u) & 255u) / 255.0;
        if (outline.colorGradingLut.x > 1.5 && blend > 0.0) {
            vec3 graded = sampleColorGradingLut(colorGradingLutTexture, hdrColor, outline.colorGradingLut.x,
                outline.colorGradingLut.y, outline.colorGradingLut.z);
            displayLinear = mix(displayLinear, graded, blend);
        }
        if(sceneWeight<1)displayLinear=mix(linearDisplay,displayLinear,sceneWeight);
        return vec4(displayLinear, 1.0);
    }
}

vec4 composeGroundGrid(vec4 scene,vec2 uv){
    if(grid.options.x<.5 || outline.diagnosticView>.5)return scene;
    mat4 inv=inverse(grid.viewProjection);
    vec4 a=inv*vec4(uv*2-1,0,1),b=inv*vec4(uv*2-1,1,1);
    vec3 nearPoint=a.xyz/a.w,farPoint=b.xyz/b.w;
    vec3 ray=farPoint-nearPoint;
    if(abs(ray.y)<1e-6)return scene;
    float t=-nearPoint.y/ray.y;
    vec3 point=nearPoint+t*ray;
    vec4 clip=grid.viewProjection*vec4(point,1);
    float depth=clip.z/clip.w;
    vec2 width=max(fwidth(point.xz),vec2(1e-5));
    vec2 minorDistance=abs(fract(point.xz-.5)-.5)/width;
    vec2 majorDistance=abs(fract(point.xz/5-.5)-.5)*5/width;
    float minor=1-clamp(min(minorDistance.x,minorDistance.y),0,1);
    float major=1-clamp(min(majorDistance.x,majorDistance.y),0,1);
    vec4 color=grid.minorColor;color.a*=minor;
    if(major>0){color=grid.majorColor;color.a*=major;}
    float xCoverage=1-clamp(abs(point.z)/width.y,0,1);
    float zCoverage=1-clamp(abs(point.x)/width.x,0,1);
    if(xCoverage>0){color=grid.xAxis;color.a*=xCoverage;}
    if(zCoverage>0){color=grid.zAxis;color.a*=zCoverage;}
    // Vulkan depth uses [0,1]. Equality lets the grid mark coplanar ground.
    float sceneDepth=texture(depthTexture,uv).r;
    if(t<0 || t>1 || clip.w<=0 || depth<0 || depth>1 || any(greaterThan(abs(point.xz),vec2(grid.options.z)))
        || depth>sceneDepth+1e-6)return scene;
    vec3 linearColor=pow(color.rgb,vec3(2.2));
    return vec4(mix(scene.rgb,linearColor,color.a),scene.a);
}

#if defined(AZURE_SHOWCASE_DISPLAY)
float luma(vec3 rgb){return dot(rgb,vec3(.2126,.7152,.0722));}
vec4 resolveShowcaseDisplay(){
    vec2 texel=1.0/vec2(textureSize(sceneColorTexture,0));
    uint samplingMode = uint(outline.sampling.x) & 255u;
    if(samplingMode > 1u){
        vec4 sum=vec4(0);
        for(int y=0;y<2;++y)for(int x=0;x<2;++x)
            sum+=shadePixel(screenUv+(vec2(x,y)-vec2(.5))*texel);
        return sum*.25;
    }else if(samplingMode > 0u && outline.diagnosticView<.5){
        vec4 center=shadePixel(screenUv);
        vec3 nw=shadePixel(screenUv+vec2(-1,-1)*texel).rgb;
        vec3 ne=shadePixel(screenUv+vec2(1,-1)*texel).rgb;
        vec3 sw=shadePixel(screenUv+vec2(-1,1)*texel).rgb;
        vec3 se=shadePixel(screenUv+vec2(1,1)*texel).rgb;
        float lc=luma(center.rgb),lnw=luma(nw),lne=luma(ne),lsw=luma(sw),lse=luma(se);
        float lo=min(lc,min(min(lnw,lne),min(lsw,lse))),hi=max(lc,max(max(lnw,lne),max(lsw,lse)));
        if(hi-lo<max(.025,hi*.125))return center;
        vec2 direction=vec2(-((lnw+lne)-(lsw+lse)),(lnw+lsw)-(lne+lse));
        float reduce=max((lnw+lne+lsw+lse)*(.25*.125),.0078125);
        direction=clamp(direction/(min(abs(direction.x),abs(direction.y))+reduce),vec2(-8),vec2(8))*texel;
        vec3 a=.5*(shadePixel(screenUv+direction*(1.0/3.0-.5)).rgb+shadePixel(screenUv+direction*(2.0/3.0-.5)).rgb);
        vec3 b=a*.5+.25*(shadePixel(screenUv-direction*.5).rgb+shadePixel(screenUv+direction*.5).rgb);
        float lb=luma(b);return vec4(lb<lo||lb>hi?a:b,1);
    }else return shadePixel(screenUv);
}

void main(){
    outputColor=resolveShowcaseDisplay();
    if(outline.colorGradingLut.w>.5)
        outputColor.rgb=colorGradingLinearToSrgb(outputColor.rgb);
}
#else
void main(){
    outputColor=composeGroundGrid(shadePixel(screenUv),screenUv);
}
#endif

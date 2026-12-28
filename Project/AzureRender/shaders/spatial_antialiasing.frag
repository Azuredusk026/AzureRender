#version 450
#extension GL_GOOGLE_include_directive : require
#include "spatial_antialiasing.glsl"
#include "color_grading_lut.glsl"
layout(binding=0) uniform sampler2D linearSource;
layout(location=0) in vec2 screenUv;
layout(location=0) out vec4 outputColor;
layout(push_constant) uniform ResolveParameters { vec4 options; } resolve;

float lineExcursion(float a, float m, float b) {
    return abs(m - clamp(m, min(a, b), max(a, b)));
}

// The 2x source is sampled with a linear, clamp-to-edge sampler. One tap
// at an adjacent output centre integrates its four supersamples. The
// wider footprint is opt-in and only used across perceptible edges.
vec3 resolveFineLines(vec3 center, vec2 stepUV) {
    vec2 dx = vec2(stepUV.x, 0.), dy = vec2(0., stepUV.y);
    vec3 nw = textureLod(linearSource, screenUv - dx - dy, 0.).rgb;
    vec3 n  = textureLod(linearSource, screenUv - dy, 0.).rgb;
    vec3 ne = textureLod(linearSource, screenUv + dx - dy, 0.).rgb;
    vec3 w  = textureLod(linearSource, screenUv - dx, 0.).rgb;
    vec3 e  = textureLod(linearSource, screenUv + dx, 0.).rgb;
    vec3 sw = textureLod(linearSource, screenUv - dx + dy, 0.).rgb;
    vec3 s  = textureLod(linearSource, screenUv + dy, 0.).rgb;
    vec3 se = textureLod(linearSource, screenUv + dx + dy, 0.).rgb;
    vec3 top = vec3(spatialLuma(nw), spatialLuma(n), spatialLuma(ne));
    vec3 mid = vec3(spatialLuma(w), spatialLuma(center), spatialLuma(e));
    vec3 bot = vec3(spatialLuma(sw), spatialLuma(s), spatialLuma(se));
    vec3 lo = min(min(top, mid), bot), hi = max(max(top, mid), bot);
    float contrast = max(hi.x, max(hi.y, hi.z)) - min(lo.x, min(lo.y, lo.z));
    if (contrast <= .10) return center;
    float rows = max(lineExcursion(top.x, top.y, top.z), max(lineExcursion(mid.x, mid.y, mid.z),
                                                           lineExcursion(bot.x, bot.y, bot.z)));
    vec3 cols = abs(mid - clamp(mid, min(top, bot), max(top, bot)));
    float ridge = max(rows, max(cols.x, max(cols.y, cols.z)));
    float weight = smoothstep(.10, .20, contrast) * mix(.72, 1., smoothstep(.05, .16, ridge));
    // Interpolate in a perceptual space so bright gaps and dark strands
    // have comparable coverage. The central cross weighs 5/8, corners 3/8.
    vec3 m = sqrt(max(center, vec3(0.)));
    vec3 axes = sqrt(max(n, vec3(0.))) + sqrt(max(s, vec3(0.)))
              + sqrt(max(w, vec3(0.))) + sqrt(max(e, vec3(0.)));
    vec3 corners = sqrt(max(nw, vec3(0.))) + sqrt(max(ne, vec3(0.)))
                 + sqrt(max(sw, vec3(0.))) + sqrt(max(se, vec3(0.)));
    vec3 filtered = mix(m, (m + axes) * .125 + corners * .09375, weight);
    return filtered * filtered;
}

void main(){
    vec3 value;
    if(resolve.options.x>1.5){
        vec2 pixel=1.0/vec2(textureSize(linearSource,0));value=vec3(0);
        for(int y=0;y<2;++y)for(int x=0;x<2;++x)
            value+=textureLod(linearSource,screenUv+(vec2(x,y)-.5)*pixel,0).rgb*.25;
        if (resolve.options.w > .5 && resolve.options.z < .5) value = resolveFineLines(value, 2. * pixel);
    }else if(resolve.options.x>.5&&resolve.options.z<.5)value=spatialEdgeResolve(linearSource,screenUv);
    else value=textureLod(linearSource,screenUv,0).rgb;
    if(resolve.options.y>.5)value=colorGradingLinearToSrgb(value);
    outputColor=vec4(value,1);
}

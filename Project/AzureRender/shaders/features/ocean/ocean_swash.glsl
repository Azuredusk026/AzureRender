#include "shore_chart.glsl"
layout(binding=10) uniform sampler2DArray shoreField;
layout(location=4) out vec4 shoreFoam;
layout(location=5) out vec2 shoreSlope;

vec4 shoreAt(vec2 uv, int layer) {
    return textureLod(shoreField, vec3(uv, layer), 0.);
}

float elevation(vec2 uv) {
    vec4 state = shoreAt(uv, 0);
    return state.x + state.w;
}

// X = coupling weight, Y = film depth, Z = wet coverage, W = retained
// moisture. The waterline and the shading both use the transported depth.
vec4 swashDisplacement(vec2 domain, inout vec3 shift, inout float compression) {
    mat2 axes = shoreAxes(water.bed.xy);
    vec2 plane = domain * axes - vec2(water.bed.z, 0.);
    float d = shoreDistance(plane, water.firstBend.xyz, water.secondBend.xyz);
    float width = water.secondBend.w;
    float orbital = smoothstep(.24 * width, 1.48 * width, -d);
    shift.xz *= orbital;
    plane += shift.xz * axes;
    d = shoreDistance(plane, water.firstBend.xyz, water.secondBend.xyz);
    float coupling = 1. - smoothstep(.42 * width, width, -d);
    float bed = water.bed.w * d;
    // Start depth limiting before entering the strip. An unbounded outer
    // trough can otherwise fall through the sand during the hand-off.
    if (-d < 1.9 * width) {
        float depth = max(0., -bed);
        float ratio = mix(.25, .60, smoothstep(.64 * width, 1.75 * width, -d));
        float limited = ratio * depth * tanh(shift.y / max(.001, ratio * depth));
        shift.y = mix(limited, shift.y, smoothstep(.75 * width, 1.9 * width, -d));
    }
    float offshoreDepth = max(0., shift.y - bed);
    if (coupling <= 0.) return vec4(0., offshoreDepth, 1., 0.);

    vec2 cell = water.shoreGrid.zw;
    vec2 texel = 1. / vec2(textureSize(shoreField, 0).xy);
    vec2 uv = (plane - water.shoreGrid.xy) * texel / cell;
    vec4 state = shoreAt(uv, 0);
    vec4 aeration = shoreAt(uv, 1);
    float wet = shoreAt(uv, 2).w;
    // Outside the simulated reach, taper to the bounded local sea level.
    // The terrain still clips the water at the same signed elevation.
    vec2 edgeDistance = min(uv, 1. - uv);
    float activeBand = smoothstep(0., .08, edgeDistance.y) * smoothstep(0., .035, edgeDistance.x);
    float height = mix(clamp(shift.y, -.42, .42), state.x + state.w, activeBand);
    float h = max(0., height - bed);
    float edge = smoothstep(.003, .030, h);
    float extent = water.firstBend.w;
    float taper = smoothstep(extent, extent + .6, d);
    // Keep just enough geometric cover to shade wet sand above the small
    // relief of the real mesh. This film does not add water to the solver.
    float cover = bed + max(.032, h);
    shift.y = mix(shift.y, cover, coupling) - taper * (max(0., cover) + .22);
    vec2 du = vec2(texel.x, 0.), dv = vec2(0., texel.y);
    vec2 gradient = .5 * vec2(elevation(uv + du) - elevation(uv - du),
                              elevation(uv + dv) - elevation(uv - dv)) / cell;
    shoreSlope = -(axes * gradient) * activeBand;
    shoreFoam = vec4(aeration.xy, axes * aeration.zw) * activeBand;
    compression = mix(compression, .66 * shoreFoam.x, coupling);
    return vec4(coupling, mix(offshoreDepth, h, coupling), edge, activeBand * wet);
}

struct Source { vec4 origin; vec4 motion; };
layout(std430, binding = 0) readonly buffer View {
    mat4 worldToClip;
    vec4 right, up, chart, sun, eyeTime, wind;
    uvec4 domain;
    Source events[];
} stream;
layout(std430, binding = 2) readonly buffer Terrain { vec4 bed[]; };

vec3 bedSample(vec2 xz) {
    vec4 chart = stream.chart;
    vec2 p = clamp((xz - chart.xy) * chart.z, vec2(0.), vec2(chart.w - 1.));
    int size = int(chart.w);
    ivec2 q = min(ivec2(p), ivec2(size - 2));
    int i = q.y * size + q.x;
    vec2 f = p - vec2(q);
    return mix(mix(bed[i].xyz, bed[i+1].xyz, f.x), mix(bed[i+size].xyz, bed[i+size+1].xyz, f.x), f.y);
}

vec4 random4(float seed) {
    vec4 p = fract(seed * vec4(.1031, .103, .0973, .1099));
    p += dot(p, p.wzxy + 33.33);
    return fract((p.xxyz + p.yzzw) * p.zywx);
}

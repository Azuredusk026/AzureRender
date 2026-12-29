layout(std430, binding = 0) readonly buffer Field { uint cells[]; };
layout(std430, binding = 1) readonly buffer View {
    mat4 cascades[4];
    vec4 splits, forward, light, shade, haze, chart, actor, pulse;
    uvec4 lattice;
    ivec2 tileOrigins[];
} scene;
layout(push_constant) uniform Surface {
    mat4 viewProjection;
    vec4 eye, sun, window;
} pc;

vec2 gridCoord(vec2 xz) {
    return (xz - pc.window.xy) * pc.window.z + .5 * (pc.window.w - 1.);
}
float envelope(vec2 xz) {
    vec2 d = abs(xz - pc.window.xy);
    float edge = pc.window.w * .5 / pc.window.z;
    return 1. - smoothstep(edge - 1., edge - .09, max(d.x, d.y));
}
vec2 sampleCell(ivec2 p) {
    return unpackHalf2x16(cells[p.y * int(pc.window.w) + p.x]);
}

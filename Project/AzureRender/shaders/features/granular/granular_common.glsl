layout(std430, binding = 0) readonly buffer Field { uint cells[]; };
layout(std430, binding = 1) readonly buffer View {
    mat4 cascades[4];
    vec4 splits, forward, light, shade, haze, chart, actor, pulse;
    vec4 soles[2];
    vec4 load;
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

float shoeWeight(vec2 p, vec4 sole, vec2 pressure) {
    vec2 axis = sole.zw - sole.xy;
    float span = dot(axis, axis);
    if (span < .000025) return 0.;
    vec2 delta = p - sole.xy;
    float t = clamp(dot(delta, axis) / span, 0., 1.);
    delta -= axis * t;
    float weight = mix(pressure.x, pressure.y, smoothstep(.08, .96, t));
    return weight * (1. - smoothstep(.046, .146, length(delta)));
}

float support(vec2 p) {
    vec2 delta = p - scene.actor.xy;
    if (dot(delta, delta) > 2.56) return 0.;
    return max(shoeWeight(p, scene.soles[0], scene.load.xy), shoeWeight(p, scene.soles[1], scene.load.zw));
}

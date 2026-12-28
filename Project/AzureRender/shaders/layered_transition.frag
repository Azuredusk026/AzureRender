#version 450
#extension GL_GOOGLE_include_directive : require
#include "layered_plate.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
layout(binding = 0) uniform sampler2D outgoing;
layout(binding = 1) uniform sampler2D incoming;
layout(binding = 2) uniform sampler2D ruleMap; // linear UNORM, not a color texture
layout(push_constant) uniform Transition {
    PlateWeather before, after;
    vec4 mixParams; // Layered2DTransition::Mode, progress, amount, feather
} p;

// Sample premultiplied linear HDR. The final color load still composites over
// the live 3D scene. Both endpoints preserve coverage exactly.
vec4 blendAt(vec2 coord, float t) {
    return mix(resolvePlate(outgoing, coord, p.before), resolvePlate(incoming, coord, p.after), t);
}

void main() {
    int mode = int(p.mixParams.x);
    float t = p.mixParams.y;
    float amount = p.mixParams.z;
    float feather = p.mixParams.w;
    if (t <= 0.0) { result = resolvePlate(outgoing, uv, p.before); return; }
    if (t >= 1.0) { result = resolvePlate(incoming, uv, p.after); return; }
    float pulse = 4.0 * t * (1.0 - t) * amount;
    if (mode == 0) {
        result = blendAt(uv, mix(t, smoothstep(0.0, 1.0, t), amount));
    } else if (mode == 1) {
        float rule = dot(texture(ruleMap, uv).rgb, vec3(.2126, .7152, .0722));
        float cutoff = mix(-feather, 1.0 + feather, t);
        float passed = smoothstep(rule - feather, rule + feather, cutoff);
        result = blendAt(uv, mix(t, passed, amount));
    } else if (mode == 2 || mode == 3) {
        vec4 flash = vec4(vec3(mode == 2 ? 0.0 : 8.0), 1.0);
        float cover = 1.0 - abs(2.0 * t - 1.0);
        vec4 plate = blendAt(uv, step(.5, t));
        result = mix(blendAt(uv, t), mix(plate, flash, smoothstep(0.0, 1.0, cover)), amount);
    } else if (mode == 4) {
        vec2 delta = (uv - 0.5) * .095 * pulse;
        vec4 mid = blendAt(uv, t);
        vec4 red = blendAt(uv + delta, t);
        vec4 blue = blendAt(uv - delta, t);
        result = vec4(red.r, mid.g, blue.b, max(mid.a, max(red.a, blue.a)));
    } else {
        vec2 d = 8.0 * pulse / vec2(textureSize(incoming, 0));
        result = .4 * blendAt(uv, t) + .15 * (blendAt(uv + d, t) + blendAt(uv - d, t)
                 + blendAt(uv + vec2(d.x, -d.y), t) + blendAt(uv + vec2(-d.x, d.y), t));
    }
}

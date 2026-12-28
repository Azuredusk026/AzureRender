#version 450

// Independent additive interference. The other screen passes and the UI do not
// participate in the signal. Alpha controls coverage and never replaces HUD alpha.
layout(binding = 0) uniform sampler2D rampTexture;
layout(binding = 1) uniform sampler2D alternateRampTexture;
layout(binding = 2) uniform sampler2D flowTexture;
layout(binding = 3) uniform sampler2D timelineTexture;
layout(location = 0) in vec2 screenUv;
layout(location = 0) out vec4 outputColor;
layout(push_constant) uniform Signal {
    vec4 timeRatioInstabilityLength;
    vec4 scaleSpeedRG;
    vec4 bRGB;
} effect;

// Integer mixing keeps the block pattern stable at rest and across devices.
uint blockKey(uvec2 grid, uint tick) {
    uint h = grid.x * 747796405u + grid.y * 2891336453u + tick * 277803737u;
    h = (h ^ (h >> 16u)) * 2246822519u;
    return h ^ (h >> 13u);
}

void main() {
    vec4 control = effect.timeRatioInstabilityLength;
    float time = max(0.0, control.x);
    uint tick = uint(mod(floor(time * effect.scaleSpeedRG.y), 65536.0));
    float dropout = textureLod(timelineTexture, vec2(time * .1, .5), 0.0).r * control.z;
    float amount = control.y * (1.0 - dropout);
    vec2 grid = vec2(max(1.0, abs(control.w) * effect.scaleSpeedRG.x), effect.scaleSpeedRG.x);
    vec2 field = textureLod(flowTexture, screenUv, 0.0).rg;
    vec2 p = screenUv;
    p.x = control.w < 0.0 ? 1.0 - p.x : p.x;
    uvec2 cell = uvec2(floor(p * grid + field));
    uint id = blockKey(cell, tick);
    float threshold = float(id & 65535u) / 65536.0;
    if (threshold >= amount) {
        outputColor = vec4(0);
        return;
    }
    vec2 shift = vec2(float((id >> 16u) & 31u), float((id >> 21u) & 31u)) / 32.0;
    vec3 first = textureLod(rampTexture, p * 8.0 + shift, 0.0).rgb;
    vec3 second = textureLod(alternateRampTexture, p * 16.0 - shift, 0.0).rgb;
    vec3 low = vec3(effect.scaleSpeedRG.zw, effect.bRGB.x);
    vec3 high = effect.bRGB.yzw;
    vec3 color = mix(low * first, high * second, field.r);
    outputColor = vec4(color, clamp(.35 + field.g, 0.0, 1.0));
}

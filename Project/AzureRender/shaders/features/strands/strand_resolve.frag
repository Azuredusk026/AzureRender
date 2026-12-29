#version 450
layout(location=0) in vec2 screenUv;
layout(location=0) out vec4 outColor;
layout(binding=0) uniform sampler2D weightedSum;
layout(binding=1) uniform sampler2D opticalDepth;
layout(push_constant) uniform Resolve { float opacity; } p;

void main() {
    vec2 w = texture(opticalDepth, screenUv).xy;
    float a = (1. - exp2(-w.y)) * p.opacity;
    vec3 sum = texture(weightedSum, screenUv).rgb;
    outColor = vec4(sum * (a / max(w.x, 1.e-7)), a);
}

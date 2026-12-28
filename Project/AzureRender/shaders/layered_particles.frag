#version 450

layout(location=0) in vec2 local;
layout(location=1) flat in vec4 tint;
layout(location=2) flat in vec2 style;
layout(location=0) out vec4 result;

void main() {
    float coverage;
    vec3 color = tint.rgb;
    if (style.x < .5) {
        float tail = smoothstep(-1.0, .8, local.y) * (1.0 - smoothstep(.62, 1.0, local.y));
        coverage = tail * (1.0 - smoothstep(.08, 1.0, abs(local.x)));
    } else if (style.x < 1.5) {
        float d2 = dot(local, local);
        float core = exp(-17.0 * d2);
        coverage = (core + .45 * exp(-4.0 * d2)) * (1.0 - smoothstep(.56, 1.0, d2));
        color *= 1.3 + 1.9 * core;
    } else {
        float u = local.x + .18 * (1.0 - local.y * local.y);
        float d = abs(u) + .94 * pow(abs(local.y), 1.65) - .83;
        float aa = clamp(fwidth(d), .025, .35);
        coverage = 1.0 - smoothstep(-aa, aa, d);
        float vein = 1.0 - smoothstep(0.0, .13, abs(u));
        color *= vec3(1.05, .56 + .63 * style.y, .75) * (.88 + .16 * local.y + .32 * vein);
    }
    float alpha = clamp(tint.a * coverage, 0.0, 1.0);
    result = vec4(color * alpha, alpha);
}

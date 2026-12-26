#version 450

layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 world;
layout(binding = 2) uniform sampler2D maskMap;
layout(push_constant) uniform Layer {
    vec4 rect, tint, camera, canvas, material, motion, ambient;
} p;

void main() {
    const vec2 corners[6] = vec2[6](vec2(0,0), vec2(1,0), vec2(1,1), vec2(0,0), vec2(1,1), vec2(0,1));
    uv = corners[gl_VertexIndex % 6];
    vec2 motion = vec2(0);
    if (p.motion.z > 0.5) {
        int cell = gl_VertexIndex / 6;
        uv = (uv + vec2(cell % 12, cell / 12)) / vec2(12,20);
        float weight = textureLod(maskMap, uv, 0.0).a;
        float t = p.canvas.w;
        float sway = sin(t * 1.54 + uv.y * 3.8) + 0.27 * sin(t * 3.1 + uv.x * 2.0);
        float breath = sin(t * 1.82 - 0.45 * uv.y);
        motion = weight * vec2(p.motion.x * sway * uv.y * uv.y, -p.motion.y * breath * (1.0 - uv.y));
    }
    world = p.rect.xy + uv * p.rect.zw + motion;
    gl_Position = vec4((world - p.camera.xy - p.canvas.xy * 0.5) * p.camera.zw * 2.0, 0.0, 1.0);
}

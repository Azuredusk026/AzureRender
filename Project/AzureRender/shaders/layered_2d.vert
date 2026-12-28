#version 450

layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 world;
layout(binding = 2) uniform sampler2D maskMap;
layout(push_constant) uniform Layer {
    vec4 rect, tint, camera, canvas, material, motion, ambient, deform;
} p;

void main() {
    const vec2 corners[6] = vec2[6](vec2(0,0), vec2(1,0), vec2(1,1), vec2(0,0), vec2(1,1), vec2(0,1));
    uv = corners[gl_VertexIndex % 6];
    vec2 motion = vec2(0);
    uint flags = uint(p.motion.z);
    bool flipY = (flags & 2u) != 0;
    if ((flags & 1u) != 0) {
        int cell = gl_VertexIndex / 6;
        uv = (uv + vec2(cell % 32, cell / 32)) / vec2(32, 40);
        vec2 lookup = flipY ? vec2(uv.x, 1.0 - uv.y) : uv;
        float weight = textureLod(maskMap, lookup, 0.0).a;
        float t = p.canvas.w * p.deform.z + p.deform.w;
        float sway = sin(t * 1.54 + uv.y * 3.8) + 0.27 * sin(t * 3.1 + uv.x * 2.0);
        float breath = sin(t * 1.82 - 0.45 * uv.y);
        // Lock the crown and the face. A phase delay from root to tip
        // follows the weight map rather than panning the source texture.
        float lock = smoothstep(.16, .47, uv.y) * (1.0 - smoothstep(.53, .70, uv.y));
        float strand = lock * smoothstep(.16, .30, abs(uv.x - .5));
        float wind = sin(2.52 * t - 8.4 * uv.y + 2.0 * uv.x) +
                     .29 * sin(4.7 * t - 16.0 * uv.y - 3.2 * uv.x);
        vec2 hair = strand * vec2(wind, .18 * cos(2.52 * t - 6.3 * uv.y));
        // Two crossing surface waves. Pin all banks to avoid cracks.
        float shore = smoothstep(0.0, .12, min(uv.y, 1.0-uv.y)) *
                      smoothstep(0.0, .08, min(uv.x, 1.0-uv.x));
        vec2 wave = shore * vec2(.6 * cos(15.0*uv.y - 2.1*t + 4.0*uv.x),
            .72 * sin(29.0*uv.x + 5.4*uv.y - 1.9*t) + .28 * sin(14.0*uv.x - 12.0*uv.y + 2.6*t));
        vec2 body = vec2(p.motion.x * sway * uv.y * uv.y, -p.motion.y * breath * (1.0 - uv.y));
        motion = weight * (body + p.deform.x * hair + p.deform.y * wave);
    }
    world = p.rect.xy + uv * p.rect.zw + motion;
    if (flipY) uv.y = 1.0 - uv.y;
    gl_Position = vec4((world - p.camera.xy - p.canvas.xy * 0.5) * p.camera.zw * 2.0, 0.0, 1.0);
}

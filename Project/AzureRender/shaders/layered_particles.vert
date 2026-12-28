#version 450

struct Particle { vec4 pose, spin, tint; };
layout(std430, binding=0) readonly buffer Particles { Particle particles[]; };
layout(push_constant) uniform Range { vec4 draw; } p; // canvas to clip scale, first, reserved
layout(location=0) out vec2 local;
layout(location=1) flat out vec4 tint;
layout(location=2) flat out vec2 style;

void main() {
    const vec2 corners[6] = vec2[6](vec2(-1,-1), vec2(1,-1), vec2(1,1), vec2(-1,-1), vec2(1,1), vec2(-1,1));
    Particle v = particles[uint(p.draw.z) + uint(gl_VertexIndex) / 6u];
    local = corners[gl_VertexIndex % 6];
    tint = v.tint;
    style = v.spin.zw;
    mat2 rotation = mat2(v.spin.y, v.spin.x, -v.spin.x, v.spin.y);
    vec2 center = v.pose.xy + rotation * (local * v.pose.zw);
    gl_Position = vec4(center * p.draw.xy, 0.0, 1.0);
}

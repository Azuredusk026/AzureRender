#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 direction;
layout(location=2) in vec3 uvLayer;
layout(location=0) out vec3 normal;
layout(location=1) out vec3 uv;
layout(push_constant) uniform Parameters { float aspect; float angle; } pc;
void main() {
    float c=cos(pc.angle), s=sin(pc.angle);
    mat3 rotation=mat3(c,0,-s, 0,1,0, s,0,c);
    vec3 p=rotation*position;
    normal=rotation*direction;
    uv=uvLayer;
    gl_Position=vec4(p.x*0.92/pc.aspect,-p.y*0.92,0.5-p.z*0.29,1);
}

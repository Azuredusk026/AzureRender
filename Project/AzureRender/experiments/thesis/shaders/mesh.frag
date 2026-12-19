#version 450
layout(location=0) in vec3 normal;
layout(location=1) in vec3 uv;
layout(set=0,binding=0) uniform sampler2DArray colors;
layout(location=0) out vec4 albedo;
layout(location=1) out vec4 normalDepth;
void main() {
    vec3 a=texture(colors,uv).rgb;
    albedo=vec4(mix(12.92*a,1.055*pow(a,vec3(1.0/2.4))-0.055,greaterThan(a,vec3(0.0031308))),1);
    normalDepth=vec4(normalize(normal),gl_FragCoord.z);
}

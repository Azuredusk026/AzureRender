#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 attenuation;
layout(binding=0) uniform sampler2D shadowMap;
layout(binding=1) uniform sampler2D sceneDepth;
layout(push_constant) uniform View {mat4 inverseVP;vec4 eye;} p;
void main(){
    float depth=texture(sceneDepth,uv).r;
    vec4 w=p.inverseVP*vec4(uv*2.-1.,depth,1.);
    vec2 coord=(w.xz/w.w-floor(p.eye.xz/(p.eye.w/128.))*(p.eye.w/128.))/p.eye.w+.5;
    float visibility=depth>=.999999?1.:texture(shadowMap,coord).r;
    attenuation=vec4(vec3(.35+.65*visibility),1.);
}

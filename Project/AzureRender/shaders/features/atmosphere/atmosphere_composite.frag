#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(binding=0) uniform sampler2D skyView;
layout(binding=1) uniform sampler3D aerial;
layout(binding=2) uniform sampler2D sceneDepth;
layout(push_constant) uniform View { mat4 inverseViewProjection; vec4 observer; } p;
const float pi=3.14159265359;
void main() {
    float depth=texture(sceneDepth,uv).r;
    vec4 world=p.inverseViewProjection*vec4(uv*2.-1.,depth,1.);
    vec3 offset=world.xyz/world.w-p.observer.xyz;
    vec3 dir=normalize(offset);
    vec2 sky=vec2(atan(dir.z,dir.x)/(2.*pi)+.5,asin(clamp(dir.y,-1.,1.))/pi+.5);
    if(depth>=.999999)color=vec4(texture(skyView,sky).rgb,1.);
    else {
        float slice=log2(1.+length(offset))/16.;
        vec4 medium=texture(aerial,vec3(sky,clamp(slice-.5/float(textureSize(aerial,0).z),0.,1.)));
        color=vec4(medium.rgb,1.-medium.a);
    }
}

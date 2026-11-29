#version 450
layout(binding=0) uniform sampler2DArray waves;
layout(push_constant) uniform Surface {mat4 vp;vec4 eye;vec4 levels;vec4 sun;vec4 light;} p;
layout(location=0) out vec3 position;
const ivec2 corners[6]=ivec2[6](ivec2(0,0),ivec2(1,0),ivec2(0,1),ivec2(1,0),ivec2(1,1),ivec2(0,1));
void main(){
    int n=int(p.levels.z),cell=gl_VertexIndex/6;
    vec2 uv=vec2(ivec2(cell%n,cell/n)+corners[gl_VertexIndex%6])/float(n);
    // Overscan keeps displaced edge vertices outside the viewport.
    vec2 ndc=(uv*2.-1.)*vec2(1.8,2.5);
    vec4 target=inverse(p.vp)*vec4(ndc,1,1);
    vec3 ray=normalize(target.xyz/target.w-p.eye.xyz);
    float dy=p.eye.w-p.eye.y;
    float d=ray.y*dy>0.?min(p.levels.w,dy/ray.y):p.levels.w;
    vec3 world=vec3(p.eye.x+ray.x*d,p.eye.w,p.eye.z+ray.z*d);
    vec3 shift=vec3(0);
    for(int i=0;i<int(p.levels.y);i++){
        float size=p.levels.x*exp2(2.*float(i));
        shift+=textureLod(waves,vec3(world.xz/size+.5/vec2(textureSize(waves,0).xy),i),0).xyz;
    }
    position=world+shift;gl_Position=p.vp*vec4(position,1);
}

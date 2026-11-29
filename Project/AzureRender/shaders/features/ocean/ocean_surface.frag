#version 450
layout(location=0) in vec3 position;
layout(location=0) out vec4 color;
layout(binding=1) uniform sampler2DArray normalsFoam;
layout(binding=3) uniform sampler2D cloudShadow;
layout(binding=2) uniform sampler2D skyView;
layout(push_constant) uniform Surface {mat4 vp;vec4 eye;vec4 levels;vec4 sun;vec4 light;} p;
const float pi=3.14159265359;
void main(){
    vec2 slope=vec2(0);float foam=0.;
    for(int i=0;i<int(p.levels.y);i++){
        float size=p.levels.x*exp2(2.*float(i));
        vec4 nf=texture(normalsFoam,vec3(position.xz/size+.5/vec2(textureSize(normalsFoam,0).xy),i));
        slope+=nf.xz/max(.08,nf.y);foam=max(foam,nf.w);
    }
    vec3 N=normalize(vec3(slope.x,1,slope.y)),V=normalize(p.eye.xyz-position),L=normalize(p.sun.xyz);
    vec3 R=reflect(-V,N);R.y=max(0.,R.y);R=normalize(R);
    vec2 sky=vec2(atan(R.z,R.x)/(2.*pi)+.5,asin(clamp(R.y,-1.,1.))/pi+.5);
    vec3 reflected=p.sun.w>.5?texture(skyView,sky).rgb:mix(vec3(.22,.42,.55),vec3(.08,.23,.45),R.y);
    float NV=max(.015,dot(N,V)),NL=max(0.,dot(N,L));
    float F=.0204+.9796*pow(1.-NV,5.);
    vec3 H=normalize(V+L);float NH=max(0.,dot(N,H)),a2=.0025;
    float D=a2/(pi*pow(NH*NH*(a2-1.)+1.,2.));
    float glint=D*.0204*NL/(4.*max(.08,NV)*max(.08,NL));
    vec2 shadowUV=(position.xz-floor(p.eye.xz/(max(1.,p.light.w)/128.))*(max(1.,p.light.w)/128.))/max(1.,p.light.w)+.5;
    float visibility=p.light.w>.5?texture(cloudShadow,shadowUV).r:1.;
    NL*=visibility;glint*=visibility;
    vec3 body=vec3(.005,.072,.083)*(.23+.77*NL);
    color=vec4(mix(body,reflected,F)+min(glint,12.)*p.light.rgb,1.);
    color.rgb=mix(color.rgb,vec3(.75,.83,.84)*(.3+.7*NL),foam);
}

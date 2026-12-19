#version 450
#ifdef LOCAL_READ
layout(input_attachment_index=0,set=0,binding=0) uniform subpassInput albedoInput;
layout(input_attachment_index=1,set=0,binding=1) uniform subpassInput normalInput;
#else
layout(set=0,binding=0) uniform sampler2D albedoInput;
layout(set=0,binding=1) uniform sampler2D normalInput;
#endif
#ifdef DYNAMIC_PATH
layout(location=2) out vec4 color;
#else
layout(location=0) out vec4 color;
#endif
layout(push_constant) uniform Parameters { float aspect; float angle; uint view; uint mesh; } pc;
void main() {
#ifdef LOCAL_READ
    vec4 a=subpassLoad(albedoInput), n=subpassLoad(normalInput);
#else
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 a=texelFetch(albedoInput,p,0), n=texelFetch(normalInput,p,0);
#endif
    if(pc.mesh!=0) {
        if(n.w>=1) { color=vec4(0.125,0.151,0.208,1); return; }
        if(pc.view==1) { color=a; return; }
        if(pc.view==2) { color=vec4((0.5+0.5*n.xyz)*(1.2-0.55*n.w),1); return; }
        vec3 N=normalize(n.xyz);
        float diffuse=dot(N,normalize(vec3(-0.54,0.74,0.51)));
        float band=diffuse>0.60?1.18:(diffuse>0.12?0.94:0.68);
        float rim=smoothstep(0.52,0.95,1.0-abs(N.z))*max(0.0,N.x+N.y*0.65);
        color=vec4(a.rgb*band+vec3(0.03,0.034,0.057)+vec3(0.49,0.62,0.8)*rim,1);
        return;
    }
    if(n.w>=1) { color=vec4(0.12,0.16,0.22,1); return; }
    float light=max(dot(normalize(n.xyz),normalize(vec3(-0.4,0.6,-1))),0);
    float band=light>0.65?1:(light>0.3?0.65:0.3);
    color=vec4(a.rgb*band,1);
}

#ifndef AZURE_PLANAR_REFLECTION_GLSL
#define AZURE_PLANAR_REFLECTION_GLSL

// Explicit taps keep boundaries premultiplied, without an extra sampler slot.
layout(set=1, rgba32f,binding=52) uniform readonly image2D planarRadiance;
vec4 planarTap(ivec2 pixel, ivec2 size) {
    return imageLoad(planarRadiance,clamp(pixel,ivec2(0),size-1));
}

vec4 samplePlanarRadiance(vec3 position, vec3 normal, float roughness) {
    vec4 plane=azurePlanar.planarEquation, surface=azurePlanar.planarSurface;
    float distanceToPlane=dot(plane,vec4(position,1));
    float alignment=dot(normal,plane.xyz);
    if(abs(distanceToPlane)>=surface.x || alignment<surface.y || roughness>=surface.z)
        return vec4(0);
    vec4 point=vec4(position-distanceToPlane*plane.xyz,1);
    vec2 aperture=abs(vec2(dot(point,azurePlanar.planarX),dot(point,azurePlanar.planarY)));
    if(max(aperture.x,aperture.y)>=1.0)return vec4(0);
    vec4 clip=azureView.worldToClip*point;
    if(clip.w<=0.0)return vec4(0);
    vec2 uv=clip.xy/clip.w*.5+.5;
    if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))))return vec4(0);
    ivec2 size=imageSize(planarRadiance);
    vec2 at=uv*vec2(size)-.5;
    ivec2 base=ivec2(floor(at));
    vec2 f=fract(at);
    vec4 value=mix(mix(planarTap(base,size),planarTap(base+ivec2(1,0),size),f.x),
                   mix(planarTap(base+ivec2(0,1),size),planarTap(base+ivec2(1),size),f.x),f.y);
    float glossRange=roughness/surface.z;
    float radius=azurePlanar.planarFilter.x*glossRange*glossRange;
    if(radius>.25) {
        const vec2 offsets[8]=vec2[8](vec2(1,0),vec2(0,1),vec2(-1,0),vec2(0,-1),
            vec2(.5,.5),vec2(-.5,.5),vec2(-.5,-.5),vec2(.5,-.5));
        vec4 filtered=vec4(0);
        for(int i=0;i<8;++i)
            filtered+=planarTap(ivec2(floor(at+.5+radius*offsets[i])),size);
        value=mix(value,filtered*.125,.8*smoothstep(.25,1.25,radius));
    }
    // Coverage is premultiplied by the clear color. Keep the probe/SSR fallback
    // in uncovered texels instead of replacing it with the render target's black.
    float fade=(1-smoothstep(.75,1.,glossRange))
        *(1-smoothstep(.75,1.,abs(distanceToPlane)/surface.x))
        *(1-smoothstep(.95,1.,max(aperture.x,aperture.y)));
    return vec4(value.rgb/max(value.a,1.e-5),value.a*surface.w*fade);
}
#endif

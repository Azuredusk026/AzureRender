#version 450
#extension GL_GOOGLE_include_directive : require
#include "medium.glsl"
#include "medium_light.glsl"
layout(location=0) in vec2 disc;
layout(location=1) flat in vec3 world;
layout(location=2) flat in float energy;
layout(location=3) flat in float distanceM;
layout(location=0) out vec4 outColor;
layout(binding=1) uniform sampler2D endpoints;

void main() {
    float r2 = dot(disc,disc);
    if (r2>=1.) discard;
    float end = abs(texelFetch(endpoints,ivec2(gl_FragCoord.xy),0).a);
    if (distanceM>=end) discard;
    vec3 origin,dir;
    viewRay(gl_FragCoord.xy/medium.viewport.xy,origin,dir);
    float edge = smoothstep(0.,.10,end-distanceM);
    vec3 radiance = .78*medium.ambient.rgb;
    if (medium.light.direction.y>0.) {
        vec3 sun = waterSun();
        float h = medium.grid.x>0. ? max(0.,medium.eye.w-world.y)/max(.01,sun.y) : 0.;
        float v = solarVisibility(world)*cloudVisibility(world.xz+sun.xz*h);
        vec3 beam = transmission(opticalLength(world,sun,h));
        radiance += (.12+.63*phaseHG(dot(dir,sun),.46))*incidentSun()*beam*v*min(3.,focusedFlux(world));
    }
    if (medium.light.energy.w>0.) {
        vec3 toLight = medium.light.positionRadius.xyz-world;
        float d2 = max(dot(toLight,toLight),.0001);
        toLight *= inversesqrt(d2);
        float power = spotPower(world,toLight,d2)*medium.light.energy.w;
        vec3 beam = transmission(opticalLength(world,toLight,sqrt(d2)));
        radiance += min(vec3(3.),medium.light.energy.rgb*power*beam*(.04+phaseHG(dot(dir,toLight),.26)));
    }
    vec3 fade = transmission(opticalLength(origin,dir,distanceM));
    float shape = (1.-r2)*(1.-r2);
    vec3 light = radiance*fade*energy*shape*edge*medium.caustic.w;
    // Premultiplied blending with zero alpha adds a small radiance
    // contribution without replacing the water already along this ray.
    outColor = vec4(light,0.);
}

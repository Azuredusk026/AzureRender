#include "transmittance_coordinates.glsl"

vec3 sampleAtmosphereTransmittance(sampler2D table,vec2 shell,float altitude,float sunCosine) {
    if (altitude > shell.y) {
        // Above the atmosphere, only rays that enter its outer shell lose light.
        if (sunCosine >= 0.) return vec3(1.);
        float b = (shell.x + altitude) * sunCosine;
        float discriminant = b*b - (altitude-shell.y)*(2.*shell.x+altitude+shell.y);
        if (discriminant <= 0.) return vec3(1.);
        sunCosine = -sqrt(discriminant)/(shell.x+shell.y);
    }
    float h = clamp(altitude, 0., shell.y);
    if (atmosphereGroundHit(shell.x, h, sunCosine)) return vec3(0.);
    ivec2 last = textureSize(table, 0) - 1;
    vec2 pixel = atmosphereTransmittanceUV(shell, h, sunCosine) * vec2(last);
    ivec2 lo = ivec2(pixel), hi = min(lo + 1, last);
    vec2 f = fract(pixel);
    vec3 lower = mix(texelFetch(table, lo, 0).rgb,
                     texelFetch(table, ivec2(hi.x, lo.y), 0).rgb, f.x);
    vec3 upper = mix(texelFetch(table, ivec2(lo.x, hi.y), 0).rgb,
                     texelFetch(table, hi, 0).rgb, f.x);
    return mix(lower, upper, f.y);
}

vec3 sampleSolarDisk(sampler2D table,vec2 shell,float h,float mu,float radius) {
    if (mu>radius || h>shell.y) return sampleAtmosphereTransmittance(table,shell,h,mu);
    vec2 segment=solarSegment(shell.x,h,mu,radius);
    return segment.y*sampleAtmosphereTransmittance(table,shell,max(h,0.),segment.x);
}

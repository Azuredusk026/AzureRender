#ifndef AZURE_VOLUME_LIGHTING
#define AZURE_VOLUME_LIGHTING
#include "light_attenuation.glsl"

// Direction is from the eye to the sample and toLight from sample
// to emitter. Reversing both gives incident and emergent light rays.
float phaseHG(float cosine, float g) {
    float q = max(.0001,1.+g*g-2.*g*clamp(cosine,-1.,1.));
    return (.25/3.141592653589793)*(1.-g*g)*inversesqrt(q)/q;
}

// Clip against the finite light sphere and positive half-cone. Avoid
// spending all strata on empty space when looking past a narrow beam.
vec2 coneSegment(vec3 fromLight,vec3 view,float limit,vec4 axis,float radius) {
    float b = dot(fromLight,view);
    float r2 = dot(fromLight,fromLight);
    float disc = b*b+radius*radius-r2;
    if (disc<=0.) return vec2(0.);
    float s = sqrt(disc);
    float lo = max(0.,-b-s), hi = min(limit,-b+s);
    if (lo>=hi || axis.w<=0.) return vec2(lo,hi);
    float v = dot(view,axis.xyz);
    float f = dot(fromLight,axis.xyz);
    if (v>0.) lo = max(lo,-f/v);
    else if (v<0.) hi = min(hi,-f/v);
    else if (f<0.) return vec2(0.);
    float cos2 = axis.w*axis.w;
    float a = v*v-cos2, h = v*f-cos2*b, c = f*f-cos2*r2;
    if (abs(a)<1e-6) {
        if (h>0.) lo = max(lo,-.5*c/h);
        else if (h<0.) hi = min(hi,-.5*c/h);
        else if (c<0.) return vec2(0.);
    } else {
        float delta = h*h-a*c;
        if (delta<0.) return a<0. ? vec2(0.) : vec2(lo,hi);
        // Vieta's product avoids subtracting nearly equal values.
        float q = -h-(h<0. ? -1. : 1.)*sqrt(delta);
        float r0 = q/a;
        float r1 = abs(q)>1e-12 ? c/q : 0.;
        float left = min(r0,r1), right = max(r0,r1);
        if (a<0.) {
            lo = max(lo,left);
            hi = min(hi,right);
        } else if (v>0.) lo = max(lo,right);
        else hi = min(hi,left);
    }
    return vec2(lo,hi);
}

float coneFalloff(vec3 outgoing,vec4 axis,float inner) {
    float cosine = dot(outgoing,axis.xyz);
    float w = inner==axis.w ? step(axis.w,cosine) :
              clamp((cosine-axis.w)/max(inner-axis.w,.000001),0.,1.);
    return w*w;
}
#endif

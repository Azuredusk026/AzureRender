// Both kernels dispatch 8 by 8. The derivative needs all 64 launch sites,
// including sites whose surface later rejects the incident ray.
// One-sided differences at the four workgroup edges keep the stencil in shared memory.
// Moving the chart by half a metre preserves both the samples and the stencil.
shared vec2 lateral[64];
float projectedArea(vec2 shift, float pitch) {
    int k = int(gl_LocalInvocationIndex);
    lateral[k] = shift;
    barrier();
    ivec2 p = ivec2(gl_LocalInvocationID.xy);
    ivec2 lo = min(p,ivec2(1));
    ivec2 hi = min(ivec2(7)-p,ivec2(1));
    vec2 scale = 1./(pitch*vec2(lo+hi));
    vec2 dx = (lateral[k+hi.x]-lateral[k-lo.x])*scale.x;
    vec2 dz = (lateral[k+8*hi.y]-lateral[k-8*lo.y])*scale.y;
    return clamp((1.+dx.x)*(1.+dz.y)-dx.y*dz.x,.03,3.);
}

// The same coefficient applies to each direction of a texel pair. This
// preserves deposited power at a fold and at a clamped map boundary.
vec2 exchangeFlux(vec2 centre,vec2 neighbour,float weight) {
    vec2 ridge = smoothstep(.39,1.38,max(centre,neighbour));
    return weight*(1.-.49*ridge)*(neighbour-centre);
}

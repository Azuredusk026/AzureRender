float compareShadowDepths(vec4 depths, float receiver, vec2 weight) {
    vec4 visible=step(vec4(receiver),depths);
    return mix(mix(visible.x,visible.y,weight.x),mix(visible.z,visible.w,weight.x),weight.y);
}
float compareShadowDepths(vec4 depths,float receiver,vec2 weight,vec2 depthPerTexel) {
    vec4 plane=receiver+vec4(
        dot(vec2(0,0)-weight,depthPerTexel),
        dot(vec2(1,0)-weight,depthPerTexel),
        dot(vec2(0,1)-weight,depthPerTexel),
        dot(vec2(1,1)-weight,depthPerTexel));
    vec4 visible=step(plane,depths);
    return mix(mix(visible.x,visible.y,weight.x),mix(visible.z,visible.w,weight.x),weight.y);
}

vec2 shadowBlockerMoments(vec4 depths, float receiver, vec2 weight) {
    vec4 covered = vec4(1.0)-step(vec4(receiver),depths);
    vec4 footprint = vec4((1.0-weight.x)*(1.0-weight.y), weight.x*(1.0-weight.y),
                         (1.0-weight.x)*weight.y, weight.x*weight.y);
    vec4 mass = covered*footprint;
    return vec2(dot(depths,mass),dot(vec4(1.0),mass));
}

float shadowDiskTexelWeight(vec2 offset, float radius) {
    // A one-texel boundary ramp approximates the area covered by the disk.
    // Every covered texel contributes once; narrow blockers cannot fall
    // between a sparse set of taps or acquire a moving spiral pattern.
    return clamp(radius + 0.5 - length(offset), 0.0, 1.0);
}
float shadowReceiverBias(float normalDotLight, float worldTexel) {
    float sine = sqrt(max(1.0-normalDotLight*normalDotLight, 0.0));
    return max(max(.003*(1.0-normalDotLight), .001), 2.0*worldTexel*sine);
}
float shadowReceiverPlaneWeight(float normalCurvature, float filterWorldRadius) {
    // Receiver-plane derivatives describe one triangle. Smooth vertex normals
    // reveal curvature; extending that triangle across a curved footprint
    // creates false, triangle-shaped blockers on the neighbouring surface.
    return 1.0-smoothstep(.01,.05,normalCurvature*filterWorldRadius);
}

float shadowContactRadius(float tileTexels, float maximumRadius) {
    // A three-texel disk at the reference density preserves the effective
    // softness of the square contact footprint while resolving every texel.
    return min(3.0 * tileTexels / 1024.0, maximumRadius);
}

#if defined(AZURE_SEPARATE_SHADOW_SAMPLER)
vec4 shadowTexelQuad(texture2D depthMap,sampler depthSampler,ivec2 base,ivec2 lo,ivec2 hi) {
#define AZURE_SHADOW_QUAD_TEXTURE sampler2D(depthMap,depthSampler)
#else
vec4 shadowTexelQuad(sampler2D depthMap,ivec2 base,ivec2 lo,ivec2 hi) {
#define AZURE_SHADOW_QUAD_TEXTURE depthMap
#endif
    if(all(greaterThanEqual(base,lo)) && all(lessThanEqual(base+ivec2(1),hi))) {
        vec2 uv=(vec2(base)+1.0)/vec2(textureSize(AZURE_SHADOW_QUAD_TEXTURE,0));
        return textureGather(AZURE_SHADOW_QUAD_TEXTURE,uv).wzxy;
    }
    return vec4(texelFetch(AZURE_SHADOW_QUAD_TEXTURE,clamp(base,lo,hi),0).r,
                texelFetch(AZURE_SHADOW_QUAD_TEXTURE,clamp(base+ivec2(1,0),lo,hi),0).r,
                texelFetch(AZURE_SHADOW_QUAD_TEXTURE,clamp(base+ivec2(0,1),lo,hi),0).r,
                texelFetch(AZURE_SHADOW_QUAD_TEXTURE,clamp(base+ivec2(1),lo,hi),0).r);
}
#undef AZURE_SHADOW_QUAD_TEXTURE

vec4 shadowPlaneQuad(ivec2 base, ivec2 lo, ivec2 hi, vec2 uv, vec2 extent, vec2 gradient) {
    vec2 first = (vec2(clamp(base, lo, hi)) + .5) / extent;
    vec2 last = (vec2(clamp(base + ivec2(1), lo, hi)) + .5) / extent;
    vec4 x = vec4(first.x, last.x, first.x, last.x) - uv.x;
    vec4 y = vec4(first.y, first.y, last.y, last.y) - uv.y;
    return x * gradient.x + y * gradient.y;
}

// Integrate max(radius - abs(x), 0) across one texel. The one-dimensional
// support is 3/5/7 texels, including two fractional ends on a shifted grid.
vec2 shadowTentPair(vec2 distanceFromCentre, float radius) {
    vec2 d = abs(distanceFromCentre);
    vec2 edge = max(vec2(0.0), radius + .5 - d);
    return mix(mix(.5 * edge * edge, radius - d, lessThanEqual(d, vec2(radius - .5))),
               radius - .25 - d * d, lessThanEqual(d, vec2(.5)));
}

#if defined(AZURE_SEPARATE_SHADOW_SAMPLER)
#define AZURE_FIXED_MAP sampler2D(depthMap, depthSampler)
#define AZURE_FIXED_ARGS depthMap, depthSampler
float fixedMainShadow(texture2D depthMap, sampler depthSampler,
#else
#define AZURE_FIXED_MAP depthMap
#define AZURE_FIXED_ARGS depthMap
float fixedMainShadow(sampler2D depthMap,
#endif
                      int kernel, vec2 uv, float receiver, ivec2 lo, ivec2 hi, vec2 depthGradient) {
    vec2 extent = vec2(textureSize(AZURE_FIXED_MAP, 0));
    vec2 centre = uv * extent - .5;
    if (kernel == 1) {
        ivec2 tap = clamp(ivec2(floor(uv * extent)), lo, hi);
        vec2 offset = (vec2(tap) + .5) / extent - uv;
        return step(receiver + dot(depthGradient, offset), texelFetch(AZURE_FIXED_MAP, tap, 0).r);
    }

    ivec2 base = ivec2(floor(centre));
    vec2 fraction = fract(centre);
    if (kernel == 2) {
        vec4 depths = shadowTexelQuad(AZURE_FIXED_ARGS, base, lo, hi);
        vec4 plane = receiver + shadowPlaneQuad(base, lo, hi, uv, extent, depthGradient);
        vec4 visible = step(plane, depths);
        return mix(mix(visible.x, visible.y, fraction.x), mix(visible.z, visible.w, fraction.x), fraction.y);
    }

    int bound = kernel - 2;
    float radius = float(bound) + .5;
    float sum = 0.0;
    for (int y = -bound; y <= bound; y += 2) {
        vec2 wy = shadowTentPair(vec2(y, y + 1) - fraction.y, radius);
        for (int x = -bound; x <= bound; x += 2) {
            vec2 wx = shadowTentPair(vec2(x, x + 1) - fraction.x, radius);
            ivec2 block = base + ivec2(x, y);
            vec4 depths = shadowTexelQuad(AZURE_FIXED_ARGS, block, lo, hi);
            vec4 plane = receiver + shadowPlaneQuad(block, lo, hi, uv, extent, depthGradient);
            sum += dot(step(plane, depths), wx.xyxy * wy.xxyy);
        }
    }
    float integral = radius * radius;
    return clamp(sum / (integral * integral), 0.0, 1.0);
}
#undef AZURE_FIXED_ARGS
#undef AZURE_FIXED_MAP

vec4 shadowDiskQuadWeights(vec2 offset, float radius) {
    vec4 x=offset.x+vec4(0,1,0,1),y=offset.y+vec4(0,0,1,1);
    return clamp(vec4(radius+.5)-sqrt(x*x+y*y),vec4(0),vec4(1));
}
vec4 shadowBlockerGridWeights(ivec2 offset,vec2 fraction){
    vec2 x=vec2(offset.x==-2?1-fraction.x:1,offset.x==2?fraction.x:1);
    vec2 y=vec2(offset.y==-2?1-fraction.y:1,offset.y==2?fraction.y:1);
    return x.xyxy*y.xxyy;
}

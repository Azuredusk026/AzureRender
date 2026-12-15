// Intersect a refracted ray with the locally horizontal bed. Reject taps
// across silhouettes or above the surface before blending the opaque sample.
vec3 shallowTransmission(vec3 sand, vec3 V, vec3 N, float depth) {
    const float waterRefractiveIndex = 1.333;
    const float minDownwardCosine = .25;
    const int bilinearTaps = 4;
    const float bedErrorFadeStartMeters = .03;
    const float bedErrorFadeEndMeters = .16;
    const float submersionFadeMeters = .04;

    vec3 ray = refract(-V, N, 1. / waterRefractiveIndex);
    vec3 target = position + ray * (depth / max(minDownwardCosine, -ray.y));
    vec4 clip = p.vp * vec4(target,1.);
    if (clip.w <= 0.) return sand;
    vec2 uv = .5 + .5 * clip.xy/clip.w;
    if (any(lessThan(uv,vec2(.001))) || any(greaterThan(uv,vec2(.999)))) return sand;
    vec2 samplePos = uv * water.wind.zw - .5;
    ivec2 first = ivec2(floor(samplePos));
    vec2 blend = fract(samplePos);
    vec3 transmitted = sand;
    for (int i = 0; i < bilinearTaps; i++) {
        ivec2 offset=ivec2(i&1,i>>1);
        ivec2 pixel=clamp(first+offset,ivec2(0),imageSize(opaqueDepth)-1);
        vec2 sampleData=imageLoad(opaqueDepth,pixel).rg;
        if (sampleData.r>=1.) continue;
        vec3 hit=opaqueHit(pixel,sampleData.r);
        float error=abs(hit.y-target.y);
        float valid = (1. - smoothstep(bedErrorFadeStartMeters, bedErrorFadeEndMeters, error))
                    * smoothstep(.0, submersionFadeMeters, position.y - hit.y);
        vec2 weight=mix(1.-blend,blend,vec2(offset));
        vec3 value=unpackUnorm4x8(floatBitsToUint(sampleData.g)).rgb;
        value/=max(1.-value,vec3(.004));
        transmitted+=(value-sand)*valid*weight.x*weight.y;
    }
    return transmitted;
}

// The depth snapshot contains the first opaque surface along the view ray.
// Restrict shallow-water transport to upward-facing beds under this fragment.
void shadeShoreline(inout vec3 body, inout float breaker, inout float residual,
                    inout vec2 contact, ShoreSample sampled, vec3 V, vec3 N, vec3 sunlight, vec3 skylight,
                    float visibility, float footprint) {
    if (sampled.depth <= 0.) return;
    float depth = sampled.depth;
    float bed = sampled.bed;
    float h = depth / water.shore.x;
    float shoal = bed * (1. - smoothstep(.30, 1., h));
    if (shoal <= 0.) return;
    // The shallow bed already carries direct light and its mesh shadows.
    vec3 sand = unpackUnorm4x8(floatBitsToUint(sampled.packedColor)).rgb;
    sand /= max(1. - sand, vec3(.004));
    sand = shallowTransmission(sand, V, N, depth);
    vec3 through = exp(-vec3(2.6, .74, .59) * h);
    vec3 pool = water.tint.rgb * (skylight * .37 + sunlight * (.072 * visibility));
    body = mix(body, sand * through + pool * (1. - through), water.shore.z * shoal);
    contact *= 1. - shoal;
    // Incoming phase progresses along wind at shallow-water speed sqrt(g h).
    // Finite local depth and a transverse turbulence field break the wavefront.
    const float gravityMetersPerSecondSquared = 9.81;
    const float minWaveDepthMeters = .08;
    const float waveDepthFraction = .35;
    const float eddyPeriodMeters = 8.;
    float speed = sqrt(gravityMetersPerSecondSquared * max(minWaveDepthMeters, waveDepthFraction * water.shore.x));
    vec2 along = water.wind.xy;
    vec2 flow = domain - along * (.28 * speed * water.optics.w);
    float lod = max(0., log2(max(footprint, .0001) * float(textureSize(foamDetail, 0).x) / eddyPeriodMeters));
    vec2 eddy = textureLod(foamDetail, flow / eddyPeriodMeters, lod).rg - .5;
    float phase = (dot(domain, along) / speed - water.optics.w) * (2. * pi / water.shore.w);
    float front = sin(phase + 2.8 * h + 1.7 * eddy.y);
    float facing = smoothstep(-.30, .30, -dot(N.xz, along));
    float runup = smoothstep(.10, 1., front + .41 * facing + .65 * eddy.x);
    float lip = 1. - smoothstep(.012, .13, h + .045 * eddy.y);
    float energy = shoal * water.shore.y;
    breaker = max(breaker, energy * (.82 * runup + .39 * lip));
    residual = max(residual, energy * (.28 + .42 * runup + .34 * lip + .30 * eddy.y));
}


// The leading lip fans out over small height variations. Keep breakup in a
// moving water chart and preserve the continuous wet boundary under it.
void swashFoam(inout float breaker, inout float residual, inout vec2 contact, float footprint) {
    const float porePeriodMeters = 6.;
    const float lacePeriodMeters = 13.;
    float lod = max(0., log2(max(.0001, footprint) * float(textureSize(foamDetail, 0).x) / porePeriodMeters));
    vec2 q=domain-water.bed.xy*(.46*swash.y+.12*water.optics.w);
    vec2 pores=textureLod(foamDetail,q / porePeriodMeters, lod).rg-.5;
    float lace=textureLod(foamDetail,q / lacePeriodMeters + .23, lod).r-.5;
    float distanceToLip=swash.y-.23+.32*pores.g+.35*lace;
    float lip=1.-smoothstep(.02,.61+.48*lace,abs(distanceToLip));
    float streak=smoothstep(-.23,.34,pores.x+.65*lace+.12*lip);
    float wash=swash.x*water.shore.y*swash.z;
    breaker=mix(breaker,wash*(.08+.73*lip+.42*streak)*(.58+.71*streak),swash.x);
    residual=mix(residual,wash*(.19+.54*lip+.54*streak),swash.x);
    contact*=1.-swash.x;
}

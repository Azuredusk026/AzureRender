// The opaque snapshot contains the sand's own specular lobe. Attenuate
// that lobe before adding the reflection at the water surface.
vec3 attenuateBedSpecular(vec3 radiance, float wet) {
    float peak = max(radiance.r, max(radiance.g, radiance.b));
    return radiance / (1. + max(0., peak - .96) * .86 * wet);
}

// Estimate the refracted ray's length from the vertical water column.
// A second intersection uses the average bed grade along the ray.
vec3 shallowTransmission(vec3 sand, vec3 V, vec3 N, float depth) {
    const float waterRefractiveIndex = 1.333;
    const float minDownwardCosine = .25;
    const int bilinearTaps = 4;
    const float bedErrorFadeStartMeters = .03;
    const float bedErrorFadeEndMeters = .16;
    const float submersionFadeMeters = .04;

    vec3 ray = refract(-V, N, 1. / waterRefractiveIndex);
    float down = max(minDownwardCosine, -ray.y);
    float distance = depth / down;
    if (water.bed.w > 0.) {
        mat2 frame = shoreAxes(water.bed.xy);
        vec2 start = position.xz * frame - vec2(water.bed.z, 0.);
        vec2 end = start + (ray.xz * frame) * distance;
        float rise = shoreDistance(end, water.firstBend.xyz, water.secondBend.xyz)
                   - shoreDistance(start, water.firstBend.xyz, water.secondBend.xyz);
        float grade = water.bed.w * rise / max(.001, distance);
        distance = depth / max(minDownwardCosine, down + grade);
    }
    vec3 target = position + ray * distance;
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
// At a graded shore the geometric column is independent of the view ray.
void shadeShoreline(inout vec3 body, inout float breaker, inout float residual,
                    inout vec2 contact, ShoreSample sampled, vec3 V, vec3 N, vec3 sunlight, vec3 skylight,
                    float visibility, float footprint) {
    bool graded = water.bed.w > 0.;
    if ((!graded && sampled.depth <= 0.) || water.shore.x <= 0.) return;
    float depth = sampled.depth;
    float bed = sampled.bed;
    float rockPath = depth / max(.03, V.y);
    float rock = depth > 0. ? (1. - bed) * (1. - smoothstep(.15, 1.15, rockPath)) : 0.;
    float column = graded ? mix(swash.y, min(.85 * rockPath, swash.y), rock) : depth;
    float h = column / water.shore.x;
    float shoal = graded ? (1. - smoothstep(.035, 1., h))
                         : bed * (1. - smoothstep(.30, 1., h));
    if (shoal <= 0.) return;
    vec3 sand = unpackUnorm4x8(floatBitsToUint(sampled.packedColor)).rgb;
    sand /= max(1. - sand, vec3(.004));
    vec3 pool = water.tint.rgb * (skylight * .37 + sunlight * (.072 * visibility));
    if (graded) {
        float direct = depth > 0. ? 1. - smoothstep(.65, 1.65, depth / water.shore.x) : 0.;
        vec3 base = mix(pool, sand, direct);
        vec3 floorLight = shallowTransmission(base, V, N, column);
        sand = mix(attenuateBedSpecular(floorLight, 1.), sand, rock);
    } else sand = shallowTransmission(sand, V, N, depth);
    float path = graded ? h / max(.45, -refract(-V, N, 1. / 1.333).y) : h;
    vec3 extinction = graded ? vec3(3., .95, .72) : vec3(2.6, .74, .59);
    vec3 through = exp(-extinction * path);
    body = mix(body, sand * through + pool * (1. - through), water.shore.z * shoal);
    contact *= 1. - shoal * (graded ? bed : 1.);
    if (graded) return;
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


void swashFoam(inout float breaker, inout float residual, inout vec2 contact) {
    float gain = water.shore.y * swash.z;
    breaker = mix(breaker, 1.32 * gain * shoreFoam.x, swash.x);
    residual = mix(residual, 1.18 * gain * shoreFoam.y, swash.x);
    // Only aerated water leaves a foam rim on submerged rock. The solid
    // and its refracted colour remain visible when the film drains.
    float agitation = smoothstep(.025, .55, max(breaker, .58 * residual));
    contact *= mix(1., swash.z * agitation, swash.x);
}

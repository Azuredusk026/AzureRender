// x = signed metres landward, y = alongshore coordinate. The bed is shared
// with the terrain generator; it remains defined even outside the viewport.
vec2 beachChart(vec2 point) {
    vec2 land = water.bed.xy;
    float u = dot(point,vec2(land.y,-land.x));
    float d = dot(point,land) - water.bed.z;
    d += water.firstBend.x * sin(water.firstBend.y*u + water.firstBend.z);
    d += water.secondBend.x * sin(water.secondBend.y*u + water.secondBend.z);
    return vec2(d,u);
}

// Compute one moving wet/dry boundary on each normal section. No travelling
// phase is evaluated inland: it would create crests ahead of the waterline.
vec4 swashDisplacement(vec2 domain, inout vec3 shift, inout float compression) {
    vec2 chart = beachChart(domain);
    float grade = water.bed.w;
    float extent = water.firstBend.w;
    float width = max(1.6*extent,water.shore.x/grade);
    float offshore = smoothstep(.12*width,width,-chart.x);
    // Horizontal orbital displacement dies first, preventing folds on the bed.
    shift.xz *= offshore*offshore;
    chart = beachChart(domain + shift.xz);
    float d = chart.x;
    float along = chart.y;
    float depth = -d * grade;
    float t = water.optics.w;
    float phase = 6.2831853*t/water.shore.w;
    float angle = dot(water.wind.xy,vec2(water.bed.y,-water.bed.x));
    phase -= along*.21*angle + .44*sin(.65*along) + .19*sin(1.91*along);
    float amplitude = extent*(.86+.081*sin(.87*along+.75*t)+.055*sin(2.64*along-.71*t));
    float advance = sin(phase+.18*sin(phase));
    float front = amplitude*(.14+.86*advance);
    float behind = front-d;
    float edge = smoothstep(-.05,.26,behind);
    float shallows = 1.-smoothstep(1.05*extent,1.8*extent,-d);
    float localDepth = max(.10,depth);
    // Depth-integrated inverse wave speed, for a uniform beach gradient.
    float delay = 2.*(sqrt(localDepth)-sqrt(.10))/(grade*sqrt(9.81));
    float travel = phase+delay*6.2831853/water.shore.w;
    float pulse = sin(travel)+.2*sin(2.*travel);
    float surge = min(.34*localDepth,.30*water.optics.z)*pulse;
    float limit = max(.03,.48*localDepth);
    float vertical = mix(surge,clamp(shift.y,-limit,limit),offshore);
    vertical = mix(vertical,shift.y,smoothstep(.72*width,1.42*width,-d));
    // A shallow wedge spreads across the slope, with a thin trailing film
    // reserved for the darkened wet sand. Beyond the runout the mesh submerges.
    float film = .032 + grade*max(0.,behind)*.60;
    float head = grade*d + film;
    float taper = smoothstep(extent,extent+.6,d);
    shift.y = mix(vertical,head,shallows)-taper*(max(0.,head)+.22);
    float plunging = smoothstep(.39,.96,pulse)*(1.-offshore);
    compression = mix(compression*offshore+.46*plunging,0.,shallows);
    // A receding sheet drains in place. The local high-water mark varies
    // along the beach rather than following the instantaneous wave front.
    float wet = 1.-smoothstep(.78*amplitude,amplitude+.1,d);
    return vec4(shallows,behind,edge,wet);
}

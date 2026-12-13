// World-space directions keep the sky fixed when the observer translates.
vec3 celestialRadiance(vec3 dir, vec3 sun, float sunPixel) {
    float night = 1. - smoothstep(-.19, -.035, sun.y);
    if (night <= 0. || dir.y <= .0) return vec3(0.);
    vec3 moon = normalize(-sun + vec3(.12, .18, -.23));
    float angle = atan(length(cross(dir,moon)),dot(dir,moon));
    float edge = smoothstep(.0045 - sunPixel, .0045 + sunPixel, angle);
    float halo = exp(-angle * 29.);
    vec3 light = vec3(.77, .85, 1.) * (2.5 * (1. - edge) + .095 * halo);

    // A conformal chart avoids stretching at octant boundaries. Map
    // star offsets back to sensor pixels for a circular point spread.
    float scale=174./(1.+dir.y);
    vec2 chart=scale*dir.xz;
    vec2 cell=floor(chart);
    vec3 h=fract(vec3(cell.xyx)*vec3(.1031,.11369,.13787));
    h+=dot(h,h.yzx+19.19);
    h=fract((h.xxy+h.yzz)*h.zyx);
    float flux=pow(h.z,28.);
    vec2 delta=fract(chart)-(.13+.74*h.xy);
    vec2 dx=dFdx(chart),dy=dFdy(chart);
    float det=max(abs(dx.x*dy.y-dx.y*dy.x),1.e-10);
    vec2 pixel=vec2(delta.x*dy.y-delta.y*dy.x,dx.x*delta.y-dx.y*delta.x)/det;
    float r2=dot(pixel,pixel);
    float sigma=.53+.28*flux;
    float spread=exp(-.5*r2/(sigma*sigma))+.038*flux*exp(-.092*r2);
    float airMass=exp(-.095/max(.012,dir.y));
    float brightness=(.46*flux+1.88*flux*flux*flux)*airMass;
    float heat=fract(h.x*39.27+h.y*17.53);
    vec3 tint=mix(vec3(.74,.85,1.),vec3(1.,.84,.68),heat);
    light+=tint*brightness*spread*edge;
    return light * night * smoothstep(.0,.10,dir.y);
}

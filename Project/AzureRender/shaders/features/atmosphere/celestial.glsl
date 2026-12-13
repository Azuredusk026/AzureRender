// World-space directions keep the sky fixed when the observer translates.
vec3 celestialRadiance(vec3 dir, vec3 sun, float sunPixel) {
    float night = 1. - smoothstep(-.19, -.035, sun.y);
    if (night <= 0. || dir.y <= .0) return vec3(0.);
    vec3 moon = normalize(-sun + vec3(.12, .18, -.23));
    float angle = atan(length(cross(dir,moon)),dot(dir,moon));
    float edge = smoothstep(.0045 - sunPixel, .0045 + sunPixel, angle);
    float halo = exp(-angle * 29.);
    vec3 light = vec3(.77, .85, 1.) * (2.5 * (1. - edge) + .095 * halo);

    // Octahedral projection of the upper hemisphere, with no azimuth seam.
    vec2 star = 105. * dir.xz / dot(abs(dir),vec3(1.));
    vec2 cell = floor(star);
    vec3 h = fract(vec3(cell.xyx) * vec3(.1031, .11369, .13787));
    h += dot(h, h.yzx + 19.19);
    h = fract((h.xxy+h.yzz)*h.zyx);
    vec2 delta = fract(star) - (.17 + .66 * h.xy);
    float magnitude = pow(h.z,36.);
    float radius = clamp(.048 + .105*magnitude + sunPixel * 66., .07, .22);
    float core = exp(-dot(delta,delta) * 3. / (radius*radius));
    light += mix(vec3(.74,.85,1.),vec3(1.,.82,.66),h.x)
           * core * (.42*pow(h.z,19.)+1.34*magnitude*magnitude) * edge;
    return light * night * smoothstep(.0,.13,dir.y);
}

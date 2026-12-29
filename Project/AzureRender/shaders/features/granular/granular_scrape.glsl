// Signed half-width points towards the outside of the stance. Deposit
// narrow striations under load, and push a broken fan out of the channel.
// All variations live in world space, also across window migrations.
void scrape(inout vec2 c, vec2 p, vec4 endpoints, float load, float halfWidth) {
    if (load <= 0.) return;
    vec2 offset = p - endpoints.xy;
    vec2 path = endpoints.zw - endpoints.xy;
    vec2 heading = brush.track.zw - brush.track.xy;
    float span = length(path);
    vec2 dir = span > .004 ? path / span : normalize(heading);
    float u = dot(offset, dir);
    float end = max(0., max(-u, u - span));
    float v = dot(offset, vec2(-dir.y, dir.x)) * sign(halfWidth);
    if (end > .24 || abs(v) > .48) return;

    // Sand crumbles in patches rather than as a pair of even ridges.
    float drift = noise(p * 2.85 + 8.) - .5;
    float grit = noise(p * 12.4) - .5;
    float chip = noise(p * 22. + 17.);
    float width = abs(halfWidth) * (1. + .38 * drift) + .026 * grit;
    float side = v + .052 * drift + .016 * grit;
    float lateral = side / width;
    float d = length(vec2(lateral, end / .185));
    float shear = .78 + .13 * smoothstep(-.7, .2, lateral) + .19 * drift;
    float rib = .095 * cos(88. * side + 2.8 * drift) + .09 * grit;
    float furrow = max(0., 1. - smoothstep(.13, 1.18, d)) * (shear + rib);
    float toe = 1. - smoothstep(.022, .216, end);
    float outer = max(0., side - width);
    float gritApron = .073 + .058 * load + .076 * drift;
    float crest = 1. - smoothstep(.0, gritApron, abs(outer - .079 - .04 * grit));
    float fan = smoothstep(.45, .84, chip + .73 * drift) *
                (1. - smoothstep(.045, .209, outer));
    float spill = smoothstep(.94, 1.32, lateral) *
                  (crest * (.53 + .59 * drift + .48 * grit) + .31 * fan);
    float inner = .14 * (1. - smoothstep(.0, .55, abs(lateral + 1.36)));
    compress(c, 1.2 * load * furrow, toe * (inner + spill) * load);
}

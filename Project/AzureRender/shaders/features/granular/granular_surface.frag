#version 450
#extension GL_GOOGLE_include_directive : require
#include "granular_common.glsl"
#include "granular_slope.glsl"
#include "granular_light.glsl"
layout(location = 0) in vec3 world;
layout(location = 1) in vec3 slope;
layout(location = 0) out vec4 color;

vec3 weights(float x) {
    return vec3(.5 * (.5 - x) * (.5 - x), .75 - x * x, .5 * (.5 + x) * (.5 + x));
}
vec3 derivative(float x) { return vec3(x - .5, -2. * x, x + .5); }

// Differentiating the quadratic basis avoids stepping in the normals at
// cell boundaries. xy = gradient, z = depression, w = compaction.
vec4 imprint(vec2 p) {
    float fade = envelope(p);
    if (fade <= 0.) return vec4(0.);
    vec2 uv = gridCoord(p);
    ivec2 center = ivec2(floor(uv + .5));
    vec2 f = uv - vec2(center);
    vec3 x = weights(f.x), y = weights(f.y), dx = derivative(f.x), dy = derivative(f.y);
    vec4 result = vec4(0.);
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            vec2 value = sampleCell(center + ivec2(i, j) - 1);
            result.xy += vec2(dx[i] * y[j], x[i] * dy[j]) * value.x;
            result.zw += value * x[i] * y[j];
        }
    }
    result.xy = .88 * tanh(result.xy * (pc.window.z / .88));
    return result * fade;
}

float interactionLight(vec2 p) {
    float charge = scene.actor.z;
    float r = distance(p, scene.actor.xy);
    float gather = exp2(-5. * r * r) * (.72 + .28 * cos(24. * r + pc.eye.w * 8.));
    float age = scene.pulse.z, strength = scene.pulse.w;
    float d = distance(p, scene.pulse.xy) - age * (2.6 + 2.3 * strength);
    return charge * gather + strength * exp2(-30. * d * d) * (1. - smoothstep(.55, 1.6, age));
}

void main() {
    vec2 p = world.xz;
    vec3 view = pc.eye.xyz - world;
    float range = length(view);
    view /= max(range, .0001);
    vec3 light = pc.sun.xyz;
    vec3 halfDir = normalize(view + light);
    float width = max(length(dFdx(p)), length(dFdy(p)));
    vec4 impact = imprint(p);
    vec2 ripple = ripples(p, slope.xy, width) * scene.light.w * (1. - .84 * impact.w);
    vec2 g = slope.xy + ripple + impact.xy;
    vec3 macro = normalize(vec3(-slope.x, 1., -slope.y));
    vec3 n = normalize(vec3(-g.x, 1., -g.y));
    float shadow = visibility(world, macro);
    float contact = distance(p, scene.actor.xy);
    float ao = (1. - .36 * scene.actor.w * exp2(-12. * contact * contact))
             * (1. - .27 * impact.w) * clamp(1. + 3.4 * impact.z, .58, 1.09);
    // Keep contact occlusion under the sole. The exposed tread already
    // darkens through compaction and the slope of its rim.
    float shoe = support(p);
    ao *= 1. - .36 * shoe * shoe;

    // Use the large-scale shape for the warm/cool division. Footprints
    // redistribute local irradiance without turning their rims into emitters.
    float diffuse = slopeLight(macro, light);
    float rim = pow(1. - clamp(dot(view, macro), 0., 1.), 3.);
    float crest = smoothstep(.04, .29, slope.z);
    float gleam = clamp(dot(n, halfDir), 0., 1.);
    float sheen = pow(gleam, 56.) + .18 * pow(gleam, 12.);
    float glints = 0.;
    if (width < .038 && scene.shade.w > 0.) {
        float grain = grains(p, width, 117.) + .43 * grains(p + 3.7, width, 56.);
        float lobe = pow(max(dot(macro, halfDir), 0.), 22.);
        glints = scene.shade.w * grain * (.014 + .105 * diffuse + 1.55 * lobe) * (1. - .82 * impact.w);
    }
    float detail = dot(-ripple, light.xz) * 1.8 + ripple.x * 1.27 - dot(impact.xy, light.xz) * 1.38;
    // Stretched grains form wind streaks across the large smooth faces.
    vec2 grainUV = mat2(.91, .42, -.42, .91) * p;
    float drift = noise(grainUV * vec2(.39, 1.11));
    float variation = .844 + .103 * drift + .063 * noise(p * 4.3)
                    + .146 * mix(.5, noise(grainUV * vec2(36., 58.)), 1. - smoothstep(.008, .021, width));
    vec3 sand = mix(scene.shade.rgb, scene.light.rgb, slopeTone(diffuse));
    sand *= variation * exp2(clamp(detail, -.86, .53));
    sand += scene.light.rgb * ((.151 * rim + .214 * crest) * (.25 + .75 * diffuse));
    sand *= mix(vec3(.52, .59, .78), vec3(1.), shadow);
    sand += mix(vec3(1.), scene.light.rgb, .6) * shadow * (.26 * sheen + glints);
    sand += scene.light.rgb * interactionLight(p) * .78;
    float fog = range / scene.haze.w;
    float air = max(1. - exp2(-2.25 * fog * fog), smoothstep(.73, .99, range / scene.forward.w));
    color = vec4(mix(sand * ao, scene.haze.rgb, air), 1.);
}

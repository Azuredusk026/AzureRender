#version 450

layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 world;
layout(location = 0) out vec4 result;
layout(binding = 0) uniform sampler2D baseMap;
layout(binding = 1) uniform sampler2D normalMap;
layout(binding = 2) uniform sampler2D maskMap;
struct Light { vec4 vectorRange, colorIntensity; };
layout(std430, binding = 3) readonly buffer Lights { Light lights[8]; };
layout(push_constant) uniform Layer {
    vec4 rect, tint, camera, canvas, material, motion, ambient, deform;
} p;

vec4 premultiply(vec4 c) { return vec4(c.rgb * c.a, c.a); }

// Average the four cell centers. The alpha centroid also steers the material
// lookup toward the visible side of a silhouette.
vec4 defocusedColor(vec2 center, vec2 cell, vec2 pixel, float amount, out vec2 shift) {
    shift = vec2(0);
    if (amount == 0.0) return premultiply(textureGrad(baseMap, center, vec2(pixel.x, 0), vec2(0, pixel.y)));
    ivec2 size = textureSize(baseMap, 0);
    if (size == ivec2(1)) return premultiply(texelFetch(baseMap, ivec2(0), 0));

    vec2 footprint = max(pixel, cell);
    vec4 sum = vec4(0);
    if (all(lessThanEqual(footprint * vec2(size), vec2(1)))) {
        // Each axis touches at most three texels. For offset f and half-step d,
        // the mean distance of f +/- d from the middle texel is max(abs(f), d).
        // Merge both bilinear weights to premultiply before interpolation.
        vec2 pos = center * vec2(size);
        ivec2 origin = ivec2(floor(pos));
        vec2 f = fract(pos) - 0.5;
        vec2 side = max(abs(f), 0.5 * cell * vec2(size));
        vec2 weights[3] = vec2[3](0.5 * (side - f), 1.0 - side, 0.5 * (side + f));
        vec3 straight = vec3(0);
        float minAlpha = 1.0;
        float maxAlpha = 0.0;
        for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) {
            float weight = weights[x].x * weights[y].y;
            if (weight == 0.0) continue;
            ivec2 offset = ivec2(x, y) - 1;
            ivec2 at = clamp(origin + offset, ivec2(0), size - 1);
            vec4 c = texelFetch(baseMap, at, 0);
            minAlpha = min(minAlpha, c.a);
            maxAlpha = max(maxAlpha, c.a);
            straight += c.rgb * weight;
            sum += premultiply(c) * weight;
            shift += (vec2(offset) - f) * (c.a * weight);
        }
        // A convex filter preserves constant coverage. A sum just below one
        // can otherwise round down in the FP16 plate and admit scene color.
        sum.a = clamp(sum.a, minAlpha, maxAlpha);
        sum.rgb = mix(straight * sum.a, sum.rgb, amount);
        shift *= amount / vec2(size);
    } else {
        // A cell spanning several texels needs its own mip footprint.
        for (int i = 0; i < 4; ++i) {
            vec2 offset = (vec2(i % 2, i / 2) - 0.5) * cell;
            vec4 c = textureGrad(baseMap, center + offset, vec2(footprint.x, 0), vec2(0, footprint.y));
            sum += premultiply(c) * 0.25;
            shift += offset * (c.a * 0.25);
        }
    }
    shift /= max(sum.a, 1e-6);
    return sum;
}

vec3 materialSample(sampler2D map, vec2 center, vec2 cell, vec2 shift, vec2 footprint) {
    // A constant fallback normal or mask has no footprint. Sample the sole
    // texel directly, independently of the aperture and implicit LOD.
    if (textureSize(map, 0) == ivec2(1)) return texelFetch(map, ivec2(0), 0).rgb;
    // Match the clipped footprint even when the material and color resolutions differ.
    vec2 margin = 0.5 / vec2(textureSize(map, 0));
    vec2 low = clamp(center - 0.5 * cell, margin, 1.0 - margin);
    vec2 high = clamp(center + 0.5 * cell, margin, 1.0 - margin);
    vec2 at = clamp(0.5 * (low + high) + shift, margin, 1.0 - margin);
    return textureGrad(map, at, vec2(footprint.x, 0), vec2(0, footprint.y)).rgb;
}

vec4 plate(out vec3 mask, out vec3 normal) {
    float radius = p.material.z;
    if (radius <= 0.35) {
        vec4 base = premultiply(texture(baseMap, uv));
        mask = texture(maskMap, uv).rgb;
        normal = texture(normalMap, uv).xyz;
        return base;
    }

    // The rect already includes pose scale. Clip the aperture in UV space
    // and count its missing area as transparent, never as repeated edge color.
    vec2 spread = radius / p.rect.zw;
    vec2 center = clamp(uv, 0.0, 1.0);
    vec2 low = min(center, spread);
    vec2 high = min(1.0 - center, spread);
    vec2 halfSpan = 0.5 * (low + high);
    // Divide only to weight clipped axes. A reciprocal approximation for
    // span / span can shade an opaque interior as translucent in FP16.
    vec2 coverage = mix(halfSpan / spread, vec2(1.0), equal(halfSpan, spread));
    // World XY is in canvas pixels. Fade out subpixel blur when zoomed out.
    float amount = smoothstep(0.35, 1.0, radius / max(1.0, fwidth(world.x)));
    center += 0.5 * (high - low) * amount;
    vec2 cell = halfSpan * amount;
    vec2 pixel = fwidth(uv), shift;
    vec4 base = defocusedColor(center, cell, pixel, amount, shift);
    vec2 footprint = max(pixel, 2.0 * cell);
    mask = materialSample(maskMap, center, cell, shift, footprint);
    normal = materialSample(normalMap, center, cell, shift, footprint);
    return base * mix(1.0, coverage.x * coverage.y, amount);
}

void main() {
    vec3 mask, normal;
    vec4 base = plate(mask, normal);
    normal = normal * 2.0 - 1.0;
    normal.y = -normal.y; // OpenGL normals, top-left canvas coordinates.
    normal = normalize(vec3(normal.xy, max(normal.z, 0.001)));
    vec3 light = p.ambient.rgb;
    vec3 rim = vec3(0);
    float facing = 1.0 - normal.z;
    vec3 position = vec3(world, p.canvas.z * p.canvas.y);
    for (int i = 0; i < int(p.material.w); ++i) {
        Light source = lights[i];
        vec3 ray = source.vectorRange.xyz;
        float attenuation = 1.0;
        if (source.vectorRange.w > 0.0) {
            ray -= position;
            float d2 = dot(ray, ray) / (source.vectorRange.w * source.vectorRange.w);
            float edge = max(1.0 - d2, 0.0);
            attenuation = edge * edge / (1.0 + 3.0 * d2);
        }
        vec3 direction = ray * inversesqrt(max(dot(ray,ray), 1e-8));
        vec3 energy = source.colorIntensity.rgb * source.colorIntensity.a * attenuation * mask.r * p.ambient.w;
        float diffuse = max(dot(normal, direction), 0.0);
        light += energy * diffuse;
        rim += energy * facing * facing * (0.2 + 0.8 * max(dot(normal.xy, direction.xy), 0.0));
    }
    vec3 albedo = base.rgb * p.tint.rgb;
    vec3 color = albedo * (light + p.material.y * mask.b) + rim * p.material.x * mask.g * base.a;
    int view = int(p.motion.w);
    if (view == 2) color = albedo;
    if (view == 3) color = (normal * 0.5 + 0.5) * base.a;
    if (view == 4) color = mask.rgb * base.a;
    if (view == 5) color = vec3(p.canvas.z * base.a);
    // Extreme grazing rim lights can exceed half-float range. Keep coverage
    // premultiplied and leave headroom for weather before the HDR bright pass.
    result = vec4(min(color, vec3(64000.0 * base.a)), base.a) * p.tint.a;
}

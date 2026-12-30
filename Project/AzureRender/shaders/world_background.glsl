// The camera sees the full-resolution equirect at zero blur. Use explicit
// levels, including at the +/-pi seam where implicit derivatives are invalid.
// Lighting always reads the original radiance independently of these controls.
vec3 azureWorldBackground(sampler2D world, vec2 uv, vec4 base, float blur, float exposure) {
    float level = clamp(blur, 0., 1.) * float(textureQueryLevels(world) - 1);
    vec3 radiance = textureLod(world, uv, level).rgb;
    return mix(base.rgb, max(radiance, vec3(0.)) * exposure, base.a);
}

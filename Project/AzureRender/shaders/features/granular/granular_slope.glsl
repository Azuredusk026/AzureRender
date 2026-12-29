// Share the windward/lee split with the dust leaving that slope.
float slopeLight(vec3 normal, vec3 sun) {
    return smoothstep(-.17, .36, dot(vec3(normal.x, .3 * normal.y, normal.z), sun));
}
float slopeTone(float light) { return light * (.26 + .74 * light); }

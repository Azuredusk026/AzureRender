// X points landward. Y runs along the straight reference shore. Bends
// displace the bed, leaving the conservation grid Cartesian in metres.
mat2 shoreAxes(vec2 land) {
    return mat2(land, vec2(land.y, -land.x));
}

// Fraction of each displacement band resolved by the shallow-water field.
float shoreBand(int layer, int count) {
    return layer == count - 1 ? 1. : (layer == count - 2 ? .72 : 0.);
}

float shoreDistance(vec2 plane, vec3 primary, vec3 secondary) {
    return plane.x + primary.x * sin(primary.y * plane.y + primary.z)
                   + secondary.x * sin(secondary.y * plane.y + secondary.z);
}

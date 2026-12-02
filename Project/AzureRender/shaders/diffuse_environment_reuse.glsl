// Both reads use the same sampler and explicit mip. Only XZ is rotated.
// Signed zero distinguishes the two sides of the equirectangular seam.
bool canReuseDiffuseEnvironmentTexel(float angle, vec2 firstXZ, vec2 nextXZ) {
    return angle == 0.0 && all(equal(floatBitsToUint(firstXZ),floatBitsToUint(nextXZ)));
}

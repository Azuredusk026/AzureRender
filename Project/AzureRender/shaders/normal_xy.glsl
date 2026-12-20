#ifndef AZURE_NORMAL_XY_GLSL
#define AZURE_NORMAL_XY_GLSL
// Decode after filtering. Packed B/A may carry other material channels.
vec3 azureDecodeNormalXY(vec2 signedXY, float deadZone) {
    vec2 xy = mix(signedXY, vec2(0.0), lessThan(abs(signedXY), vec2(deadZone)));
    float z = sqrt(max(0.0, 1.0 - dot(xy, xy)));
    return vec3(xy, max(z, 1.0 / 2048.0));
}
#endif

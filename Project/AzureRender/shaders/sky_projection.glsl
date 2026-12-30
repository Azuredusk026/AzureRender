// Ray and shell origin are expressed in the same rotated coordinate frame.
// w = 1 - dot(origin, origin) while the camera is inside a fixed sphere.
vec3 domeDirection(vec3 ray, vec4 origin, mat2 rotation) {
    if (origin.w <= 0.) return ray;
    origin.xz = rotation * origin.xz;
    float b = dot(origin.xyz, ray);
    float root = sqrt(b * b + origin.w);
    float distanceToShell = b > 0. ? origin.w / (root + b) : root - b;
    return origin.xyz + distanceToShell * ray;
}

// R/G carry the high bytes, B/A the low bytes. Linear interpolation
// commutes with decoding, even where a low byte rolls over.
vec2 domeCoordinates(vec3 ray, vec4 lens, vec4 origin, mat2 rotation,
                     sampler2D coordinates, bool mapped) {
    vec3 direction = domeDirection(ray, origin, rotation);
    vec2 uv = domeUv(direction, lens);
    if (!mapped || direction.y < -.5 || any(lessThan(uv, vec2(0))) || any(greaterThan(uv, vec2(1)))) return uv;
    vec4 packedUv = textureLod(coordinates, uv, 0.);
    vec2 bias = (65280. * packedUv.rg + 255. * packedUv.ba - 32768.) / 65536.;
    return uv + bias;
}

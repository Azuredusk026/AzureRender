// Distances are measured from each pixel's origin on the camera plane.
struct CloudViewRay { vec3 origin; vec3 direction; float surfaceDistance; };

CloudViewRay cloudViewRay(mat4 inverseVP, vec3 eye, vec2 uv, float depth) {
    vec2 ndc = uv * 2. - 1.;
    vec4 world = inverseVP * vec4(ndc, depth, 1.);
    vec3 offset = world.xyz / world.w - eye;
    if (all(equal(vec3(inverseVP[0].w, inverseVP[1].w, inverseVP[2].w), vec3(0.)))) {
        vec3 direction = normalize(inverseVP[2].xyz / inverseVP[3].w);
        vec4 nearPoint = inverseVP * vec4(ndc, 0., 1.);
        vec3 nearOffset = nearPoint.xyz / nearPoint.w - eye;
        vec3 origin = eye + (nearOffset - direction * dot(nearOffset, direction));
        return CloudViewRay(origin, direction, dot(offset, direction));
    }
    return CloudViewRay(eye, normalize(offset), length(offset));
}
float cloudSceneLimit(CloudViewRay ray, float depth) {
    return depth >= .999999 ? 90000. : ray.surfaceDistance;
}

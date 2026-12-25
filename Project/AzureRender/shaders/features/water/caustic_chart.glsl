// World-locked chart in metres. A flat interface maps every depth to
// its entry point, so translating the camera only moves the guard band.
const float chartSpan = 16.;
const float shallowPlane = .44;
vec3 waterSun() {
    vec3 sun = medium.light.direction.xyz;
    return medium.grid.x>0. ? -refract(-sun,vec3(0.,1.,0.),1./medium.scatter.w) : sun;
}
vec2 meanSlope() {
    vec3 incoming = waterSun();
    return incoming.xz/max(.01,incoming.y);
}
vec2 chartCentre() {
    float h = clamp(medium.eye.w-medium.eye.y-3.*medium.light.forward.y,0.,medium.caustic.y);
    // Centre the guarded chart ahead of the eye. Half-metre steps are
    // exactly twelve receiver texels and twenty-four launch samples.
    vec2 aim = medium.eye.xz+3.*medium.light.forward.xz+h*meanSlope();
    return .5*floor(2.*aim+.5);
}

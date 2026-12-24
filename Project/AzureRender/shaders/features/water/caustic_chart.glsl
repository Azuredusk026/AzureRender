// World-locked chart in metres. A flat interface maps every depth to
// its entry point, so translating the camera only moves the guard band.
const float chartSpan = 32.;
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
    float h = clamp(medium.eye.w-medium.eye.y,0.,medium.caustic.y);
    return floor(medium.eye.xz+h*meanSlope()+.5);
}

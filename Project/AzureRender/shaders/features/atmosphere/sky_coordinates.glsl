// A quadratic latitude distribution resolves the narrow optical gradient at sea level.
const float skyPi=3.14159265359;
vec2 skyUV(vec3 ray){
    float height=asin(clamp(ray.y,-1.,1.))/(.5*skyPi);
    return .5+.5*vec2(atan(ray.z,ray.x)/skyPi,sign(height)*sqrt(abs(height)));
}
vec3 skyDirection(vec2 uv){
    vec2 signedUV=2.*uv-1.;
    float azimuth=skyPi*signedUV.x;
    float elevation=.5*skyPi*signedUV.y*abs(signedUV.y);
    return vec3(cos(elevation)*cos(azimuth),sin(elevation),cos(elevation)*sin(azimuth));
}

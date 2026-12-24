#ifndef AZURE_WATER_TRANSPORT
#define AZURE_WATER_TRANSPORT

// Unpolarized dielectric reflectance. The ratio is the index on the
// incident side divided by the index on the transmitted side.
float dielectric(float cosine,float relativeIndex) {
    if (relativeIndex==1.) return 0.;
    float sin2 = relativeIndex*relativeIndex*max(0.,1.-cosine*cosine);
    if (sin2>=1.) return 1.;
    float transmitted = sqrt(1.-sin2);
    float s = (relativeIndex*cosine-transmitted)/max(1e-5,relativeIndex*cosine+transmitted);
    float p = (cosine-relativeIndex*transmitted)/max(1e-5,cosine+relativeIndex*transmitted);
    return .5*(s*s+p*p);
}

vec3 directTransmission(vec3 extinction, float path) {
    return exp(-extinction * path);
}

// Integrate exp(-falloff * (Y - reference)) over the segment. Use the
// denser end for the exponential to keep both ray directions well behaved.
float columnMass(vec3 start, vec3 end, float lengthM, float falloff, float reference) {
    float delta = abs(end.y - start.y) * falloff;
    float ratio = delta < .001 ? 1. - delta * (.5 - delta / 6.) : (1. - exp(-delta)) / delta;
    return lengthM * ratio * exp(clamp((reference - min(start.y, end.y)) * falloff, -32., 24.));
}

// The soft ellipsoid has density (1-r^2)^2, which has zero slope at its rim.
// Clip the quadratic in ray distance and integrate the kernel analytically.
float cloudPrimitive(float h, float value) {
    float square = value * value;
    return value * (h * h - square * (2. * h / 3. - square * .2));
}
float localMass(vec3 start, vec3 dir, float lengthM, vec4 region, vec3 radii) {
    if (region.w <= 0. || lengthM <= 0.) return 0.;
    vec3 origin = (start-region.xyz) / radii;
    vec3 along = dir / radii;
    float speed = length(along);
    vec3 unitDir = along / max(speed, 1e-8);
    float mid = -dot(origin, unitDir);
    vec3 nearest = origin + mid*unitDir;
    float h = 1. - dot(nearest, nearest);
    if (h <= 0.) return 0.;
    float w = sqrt(h);
    float a = max(-w,-mid), b = min(w,lengthM*speed-mid);
    if (b <= a) return 0.;
    return region.w * max(0.,cloudPrimitive(h,b) - cloudPrimitive(h,a)) / max(speed,1e-8);
}
vec3 extinctionWeight(vec3 sigmaA, vec3 sigmaS) {
    return sigmaS / max(sigmaA+sigmaS,vec3(1e-8));
}
float segmentMass(vec3 origin, vec3 dir, float d, vec2 layer, vec4 region, vec3 radii) {
    float mass = layer.x>0. ? columnMass(origin,origin+dir*d,d,layer.x,layer.y) : d;
    return mass + localMass(origin,dir,d,region,radii);
}
// The sky occupies the upper hemisphere. The diffuse field loses
// downwelling light with depth, leaving a small floor from the seabed.
vec3 waterAmbient(vec3 radiance, float depth, float viewY, vec3 extinction) {
    float sky = smoothstep(-.94,.80,viewY);
    return radiance * (.24 + .98*sky) * (.17 + .83*exp(-extinction * max(0.,depth)));
}
vec3 transportSegment(vec3 source, vec3 transmission, vec3 ambient) {
    return transmission * source + (1. - transmission) * ambient;
}
#endif

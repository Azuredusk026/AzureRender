// Spherical shell radius, altitude and distances are in metres.
float atmosphereHorizonDistance(float radius, float h) {
    return sqrt(max(0., h * (2. * radius + h)));
}

bool atmosphereGroundHit(float radius, float h, float mu) {
    return mu < -atmosphereHorizonDistance(radius, h) / (radius + h);
}

// Finite angular source at a spherical horizon. Approximate the area
// of a circular segment with a C1 ramp, and move the sampled ray toward
// the visible portion as the lower limb sets.
vec2 solarSegment(float radius, float h, float mu, float angularRadius) {
    h = max(h, 0.);
    float tangent = -atmosphereHorizonDistance(radius,h)/(radius+h);
    float width = max(angularRadius, .0001);
    float visible = smoothstep(-width,width,mu-tangent);
    return vec2(max(tangent,mu+width*(1.-visible)), visible);
}

float atmosphereTopDistance(vec2 shell, float h, float mu) {
    float b = (shell.x + h) * mu;
    float q = (shell.y - h) * (2. * shell.x + shell.y + h);
    float root = sqrt(max(0., b * b + q));
    return b < 0. ? root - b : q / max(1e-7, root + b);
}

// Endpoints are the centres of the first and last LUT texels.
vec2 atmosphereTransmittanceUV(vec2 shell, float h, float mu) {
    float rho = atmosphereHorizonDistance(shell.x, h);
    float top = atmosphereHorizonDistance(shell.x, shell.y);
    float near = shell.y - h;
    return clamp(vec2((atmosphereTopDistance(shell, h, mu) - near) / max(1e-4, top + rho - near),
                      rho / top), 0., 1.);
}

layout(std430,binding=0) readonly buffer CloudFrame {
    mat4 vp,previousVP,inverseVP;
    vec4 eyeTime, layer, wind, sun, irradiance, temporal, curvature, scattering, tint;
    vec4 shadow; // x = ground shadow span, y = request background for secondary rays
    vec2 atmosphereShell;
} cloud;

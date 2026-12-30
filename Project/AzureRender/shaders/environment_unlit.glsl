#ifndef AZURE_ENVIRONMENT_UNLIT_GLSL
#define AZURE_ENVIRONMENT_UNLIT_GLSL

// Base multiplier is constant for the selected surface light and material.
// Alpha belongs to coverage. Emission bypasses both vertex and light tint.
vec3 azureEnvironmentBase(vec3 base, vec3 vertex, vec4 response) {
    return base * response.rgb * mix(vec3(1.0), vertex, response.w);
}
#endif

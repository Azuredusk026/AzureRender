// The view and lighting records are the complete set 0 contract.
layout(std140, set = 0, binding = 0) uniform ViewUniforms {
    vec4 cameraPosition;
    vec4 cameraForward; // xyz world forward, w frame time in seconds
    vec4 cameraRight; // w is horizontal sample jitter in pixels
    vec4 cameraUp; // w is vertical sample jitter in pixels
    vec4 clipViewport; // near, far, width, height
    mat4 worldToClip;
} azureView;

layout(std140, set = 0, binding = 1) uniform LightingUniforms {
    vec4 clusterGrid;
    vec4 clusterLighting;
    vec4 mainLightDirection;
    vec4 cascadeSplits;
    vec4 cascadeDepthRanges;
    vec4 cascadeWorldDiameters;
    vec4 probeCenter;
    vec4 probeHalfExtents;
    vec4 probeCapture;
    vec4 probeParameters;
    vec4 irradianceOriginSpacing;
    vec4 irradianceDimensionsEnabled;
    vec4 irradianceParameters;
    vec4 nprDirectionBias;
    vec4 nprGainFloor;
    vec4 nprAmbientColor;
    vec4 nprComposition;
    vec4 nprMainRadiance;
    vec4 nprLightingParameters;
} azureLighting;

layout(std140, set = 2, binding = 3) uniform ReferenceCameraUniforms {
    vec4 referenceColumns[4];
    vec4 referenceJitter;
    uvec4 referenceControl;
    vec4 referenceOffset;
} azureReference;

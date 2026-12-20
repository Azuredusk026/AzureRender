#version 450

// Evaluate the shared pose directly. Reflected objects need not occur in the
// primary eye's visible subset or its optional compute skinning batch.
layout(std140,binding=0) uniform Camera {
    layout(offset=448) mat4 worldToClip;
    layout(offset=800) vec4 plane;
    vec4 apertureX,apertureY,surface,filterSettings;
} camera;
layout(std430,binding=10) readonly buffer JointData { mat4 matrices[]; } pose;
layout(push_constant) uniform Draw {
    mat4 model;
    uvec4 indices;
    vec4 controls;
    vec4 coverage;
} drawData;
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=3) in vec2 texcoord;
layout(location=4) in uvec4 joints;
layout(location=5) in vec4 weights;
layout(location=6) in vec3 morph0;
layout(location=7) in vec3 morph1;

layout(location=0) out vec2 uv;
layout(location=1) out vec3 worldNormal;
layout(location=2) out float clipDistance;
layout(location=3) out vec3 worldPosition;

void main() {
    uvec4 palette = joints + drawData.indices.x;
    mat4 skin = weights.x * pose.matrices[palette.x] + weights.y * pose.matrices[palette.y]
              + weights.z * pose.matrices[palette.z] + weights.w * pose.matrices[palette.w];
    mat4 world = drawData.model * skin;
    vec3 local = position + drawData.controls.x * morph0 + drawData.controls.y * morph1;
    vec3 incident = (world * vec4(local,1)).xyz;
    float distanceToPlane = dot(camera.plane, vec4(incident,1));
    vec3 reflected = incident - 2.0 * distanceToPlane * camera.plane.xyz;
    gl_Position = camera.worldToClip * vec4(reflected,1);
    clipDistance = distanceToPlane - camera.filterSettings.y;
    uv = texcoord;
    mat3 basis = mat3(world);
    worldNormal = abs(determinant(basis)) > 1.e-9 ? transpose(inverse(basis)) * normal : camera.plane.xyz;
    worldPosition = incident;
}

#include "scene_camera_fields.glsl"
#include "reference_camera_fields.glsl"

layout(std140, set = 2, binding = 0) uniform FaceSdfUniforms {
    vec4 faceLightDirection;
    vec4 faceSdfParameters;
    vec4 faceSdfShadowColor;
} azureFace;

layout(std140, set = 2, binding = 1) uniform PlanarUniforms {
    vec4 planarEquation;
    vec4 planarX;
    vec4 planarY;
    vec4 planarSurface;
    vec4 planarFilter;
} azurePlanar;

layout(std140, set = 2, binding = 2) uniform SkyUniforms {
    vec4 skyRight;
    vec4 skyUp;
    vec4 skyForward;
    vec4 skyColor;
    vec4 skyParameters;
} azureSky;

layout(std140, set = 2, binding = 4) uniform ReflectionUniforms {
    vec4 screenReflectionTrace;
    vec4 screenReflectionQuality;
} azureReflection;

layout(std140, set = 2, binding = 5) uniform SurfaceUniforms {
    vec4 renderingParameters;
    vec4 showcaseParameters;
    vec4 qaParameters;
    vec4 unlitGrade;
    vec4 unlitColorGain;
} azureSurfaceView;

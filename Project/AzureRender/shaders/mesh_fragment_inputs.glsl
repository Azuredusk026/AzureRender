// The plain mesh vertex program feeds both layered transparency and regular shading.
layout(location = 0) AZURE_SAMPLE in vec3 worldNormal;
layout(location = 1) AZURE_SAMPLE in vec4 worldTangent;
layout(location = 2) AZURE_SAMPLE in vec2 textureCoordinate;
layout(location = 2, component = 2) AZURE_SAMPLE in vec2 lightmapCoordinate;
layout(location = 3) AZURE_SAMPLE in vec3 worldPosition;
layout(location = 4) AZURE_SAMPLE in vec4 shadowPositions[4];
layout(location = 8) AZURE_SAMPLE in float eyebrowRegion;
layout(location = 8, component = 1) AZURE_SAMPLE in vec3 vertexColorRgb;
layout(location = 0, component = 3) AZURE_SAMPLE in float vertexColorAlpha;
layout(location = 9) flat in vec4 instanceFaceDirection;
layout(location = 10) flat in mat4 instanceFaceFrame;
layout(location = 14) AZURE_SAMPLE in vec3 opacityCoordinate;

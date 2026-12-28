#version 450
#extension GL_GOOGLE_include_directive : require
#include "layered_plate.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
layout(binding = 0) uniform sampler2D radiance;
layout(push_constant) uniform Weather { PlateWeather plate; } p;

void main() { result = resolvePlate(radiance, uv, p.plate); }

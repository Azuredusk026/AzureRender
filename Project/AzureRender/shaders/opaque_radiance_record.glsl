#ifndef AZURE_RADIANCE_SET
#define AZURE_RADIANCE_SET 1
#endif
// The clear pass binds only the first N words and fills them with UINT_MAX.
// A second owner invalidates the pixel until the next clear, even for an identical key.
layout(set=AZURE_RADIANCE_SET, std430, binding = AZURE_RADIANCE_BINDING)
#if !defined(AZURE_OPAQUE_SNAPSHOT) && !defined(AZURE_RADIANCE_TEST)
readonly
#endif
buffer OpaqueRadianceRecords {
    uint words[];
} opaqueRadiance;

uint opaquePixelCount() {
    return uint(opaqueRadiance.words.length()) / 11u;
}

#if defined(AZURE_OPAQUE_SNAPSHOT) || defined(AZURE_RADIANCE_TEST)
void storeOpaqueRecord(uint pixel, uvec4 key, vec3 beauty, vec3 response, vec3 specular, bool eligible) {
    if (!eligible || key.z == 0xffffffffu || any(isnan(beauty)) || any(isinf(beauty)) ||
        !all(lessThanEqual(abs(response), vec3(65504.0))) || !all(lessThanEqual(abs(specular), vec3(65504.0)))) {
        atomicExchange(opaqueRadiance.words[pixel], 0u);
        return;
    }
    if (atomicCompSwap(opaqueRadiance.words[pixel], 0xffffffffu, 1u) != 0xffffffffu) {
        atomicExchange(opaqueRadiance.words[pixel], 0u);
        return;
    }
    uint count = opaquePixelCount();
    uint identity = count + 4u * pixel;
    for (uint i = 0u; i < 4u; ++i) opaqueRadiance.words[identity+i] = key[i];
    uint payload = 5u * count + 6u * pixel;
    opaqueRadiance.words[payload] = packHalf2x16(response.rg);
    opaqueRadiance.words[payload+1u] = packHalf2x16(vec2(response.b, specular.r));
    opaqueRadiance.words[payload+2u] = packHalf2x16(specular.gb);
    opaqueRadiance.words[payload+3u] = floatBitsToUint(beauty.r);
    opaqueRadiance.words[payload+4u] = floatBitsToUint(beauty.g);
    opaqueRadiance.words[payload+5u] = floatBitsToUint(beauty.b);
}
#endif
#if !defined(AZURE_OPAQUE_SNAPSHOT)
bool matchesOpaqueRecord(uint pixel, uvec4 key) {
    if (key.z == 0xffffffffu || opaqueRadiance.words[pixel] != 1u) return false;
    uint identity = opaquePixelCount() + 4u * pixel;
    for (uint i = 0u; i < 4u; ++i)
        if (opaqueRadiance.words[identity+i] != key[i]) return false;
    return true;
}

vec3 resolveOpaqueRecord(uint pixel, vec4 reflection) {
    uint payload = 5u * opaquePixelCount() + 6u * pixel;
    vec2 a = unpackHalf2x16(opaqueRadiance.words[payload]);
    vec2 b = unpackHalf2x16(opaqueRadiance.words[payload+1u]);
    vec2 c = unpackHalf2x16(opaqueRadiance.words[payload+2u]);
    vec3 beauty = uintBitsToFloat(uvec3(opaqueRadiance.words[payload+3u],
        opaqueRadiance.words[payload+4u], opaqueRadiance.words[payload+5u]));
    return beauty + reflection.a * (vec3(a,b.x) * reflection.rgb - vec3(b.y,c));
}
#endif

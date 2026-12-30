#ifndef AZURE_MATERIAL_CUTOUT_GLSL
#define AZURE_MATERIAL_CUTOUT_GLSL

// Gpu draw modes agree with MaterialCutout. The ordered pattern is fixed to
// the current raster grid, including depth, motion and reflected views.
const int AZURE_CUTOUT_BAYER4 = 3;

bool azureCutoutMode(int mode) {
    return mode == 1 || mode == AZURE_CUTOUT_BAYER4;
}

float azureBayerThreshold(vec2 pixel) {
    const int rank[16] = int[16](1,9,3,11, 13,5,15,7, 4,12,2,10, 16,8,14,6);
    ivec2 tile = ivec2(floor(pixel)) & ivec2(3);
    return float(17 - rank[4 * tile.x + tile.y]) / 17.0;
}

bool azureCutoutCovered(int mode, float parameter, float alpha) {
    if (mode != AZURE_CUTOUT_BAYER4) return mode != 1 || alpha >= parameter;
    float amount = alpha * parameter;
    float delta = amount - azureBayerThreshold(gl_FragCoord.xy);
#if defined(AZURE_GEOMETRY_SAMPLES)
    // Deterministic alpha-to-coverage at the actual sample positions.
    float width = fwidth(amount);
    float fraction = clamp(1.0 + (delta - .5 * width) / max(.0001, width), 0.0, 1.0);
    return fraction > gl_SamplePosition.x;
#else
    return delta >= 0.0;
#endif
}
#endif

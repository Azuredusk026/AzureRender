// Scene bindings are isolated here. Each material can reuse the interpolated SH terms.
IrradianceTerms sampleSceneIrradiance(vec3 position, vec3 normal, bool spatialSurface) {
    uint mode = uint(azureLighting.irradianceDimensionsEnabled.w + .5);
    if ((mode & 1u) == 0u) return emptyIrradianceTerms();
    if (spatialSurface) {
        vec2 pixel = irradianceQueryPixel(gl_FragCoord.xy, azureView.clipViewport.w, mode);
        vec3 direction = vec3(1.0);
#if defined(AZURE_IRRADIANCE_CLIPMAP)
        if ((mode & 4u) != 0u) direction = irradianceCells[1].xyz + irradianceCells[2].xyz + irradianceCells[3].xyz;
#endif
        position = irradianceQueryPosition(position, normal, pixel, azureLighting.irradianceParameters.yzw, direction);
    }
#if defined(AZURE_IRRADIANCE_CLIPMAP)
    vec4 parameters[13];
    for (int i = 0; i < 13; ++i) parameters[i] = irradianceCells[i];
    IrradianceClipmapResult clip = evaluateIrradianceClipmap(irradianceClipmapTextures, parameters, position);
    return IrradianceTerms(clip.coefficients, mat3x4(0), vec3(0), 1.0);
#else
    return sampleIrradianceGrid(position, azureLighting.irradianceOriginSpacing,
        ivec3(azureLighting.irradianceDimensionsEnabled.xyz), (mode & 8u) != 0u);
#endif
}

vec4 evaluateIrradianceVolume(vec3 position, vec3 normal, bool surfaceReceiver) {
    IrradianceTerms sh = sampleSceneIrradiance(position, normal, surfaceReceiver);
    vec3 light = vec4(normal, 1.0) * sh.linear + quadraticIrradiance(sh, normal);
    return vec4(max(light, vec3(0)) * azureLighting.irradianceParameters.x, sh.weight);
}

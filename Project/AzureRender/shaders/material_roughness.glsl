// Normal-map alpha stores the length of the filtered normal. Screen derivatives
// include shading detail, so only their contribution has a separate upper bound.
float filteredMaterialRoughness(float perceptualRoughness, float normalLength, vec3 normalDx, vec3 normalDy) {
    float textureVariance = max(1.0 - normalLength, 0.0);
    float screenVariance = min(dot(normalDx, normalDx) + dot(normalDy, normalDy), 0.25);
    float variance = textureVariance + screenVariance;
    return clamp(sqrt(perceptualRoughness * perceptualRoughness + variance * 0.25), 0.08, 1.0);
}

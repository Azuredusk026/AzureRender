// Shared logarithmic light-grid addressing for lit mesh materials.
uint azureMaterialClusterIndex() {
    uint gridX = max(uint(azureLighting.clusterGrid.x), 1U);
    uint gridY = max(uint(azureLighting.clusterGrid.y), 1U);
    uint gridZ = max(uint(azureLighting.clusterGrid.z), 1U);
    vec2 screenUv = AZURE_FRAGMENT_COORD.xy / max(azureView.clipViewport.zw, vec2(1.0));
    uint clusterX = min(uint(clamp(screenUv.x, 0.0, 0.999999) * float(gridX)), gridX - 1U);
    uint clusterY = min(uint(clamp(screenUv.y, 0.0, 0.999999) * float(gridY)), gridY - 1U);
    float nearDepth = max(azureView.clipViewport.x, 0.001);
    float farDepth = max(azureView.clipViewport.y, nearDepth + 0.001);
    float viewDepth = max(
        dot(worldPosition - azureView.cameraPosition.xyz, azureView.cameraForward.xyz),
        nearDepth);
    float logarithmicDepth = log(viewDepth / nearDepth)
        / log(farDepth / nearDepth);
    uint clusterZ = min(
        uint(clamp(logarithmicDepth, 0.0, 0.999999) * float(gridZ)),
        gridZ - 1U);
    return (clusterZ * gridY + clusterY) * gridX + clusterX;
}

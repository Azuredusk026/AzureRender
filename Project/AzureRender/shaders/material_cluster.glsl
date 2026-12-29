// Shared logarithmic light-grid addressing for lit mesh materials.
uint azureMaterialClusterIndex() {
    uint gridX = max(uint(camera.clusterGrid.x), 1U);
    uint gridY = max(uint(camera.clusterGrid.y), 1U);
    uint gridZ = max(uint(camera.clusterGrid.z), 1U);
    vec2 screenUv = AZURE_FRAGMENT_COORD.xy / max(camera.clusterDepth.zw, vec2(1.0));
    uint clusterX = min(uint(clamp(screenUv.x, 0.0, 0.999999) * float(gridX)), gridX - 1U);
    uint clusterY = min(uint(clamp(screenUv.y, 0.0, 0.999999) * float(gridY)), gridY - 1U);
    float nearDepth = max(camera.clusterDepth.x, 0.001);
    float farDepth = max(camera.clusterDepth.y, nearDepth + 0.001);
    float viewDepth = max(
        dot(worldPosition - camera.cameraPosition.xyz, camera.cameraForward.xyz),
        nearDepth);
    float logarithmicDepth = log(viewDepth / nearDepth)
        / log(farDepth / nearDepth);
    uint clusterZ = min(
        uint(clamp(logarithmicDepth, 0.0, 0.999999) * float(gridZ)),
        gridZ - 1U);
    return (clusterZ * gridY + clusterY) * gridX + clusterX;
}

struct ClusterLight {
    vec4 positionRadius;
    vec4 colorIntensity;
    vec4 directionOuter;
    vec4 coneType;
    vec4 boxRows[3];
    vec4 boxParameters;
    vec4 characterResponse;
};
layout(set=1, std430, binding = 14) readonly buffer SceneLightBuffer {
    ClusterLight lights[];
} sceneLightData;
layout(set=1, std430, binding = 15) readonly buffer ClusterHeaderBuffer {
    uvec2 clusters[];
} clusterHeaderData;
layout(set=1, std430, binding = 16) readonly buffer ClusterIndexBuffer {
    uint indices[];
} clusterIndexData;

// Receiver range layout v2: four consecutive uvec2 records per cluster.
const uint AZURE_CLUSTER_RECEIVER_RANGE_COUNT=4U;
const uint AZURE_CLUSTER_SURFACE_RANGE=0U;
const uint AZURE_CLUSTER_CHARACTER_RANGE=1U;
const uint AZURE_CLUSTER_SURFACE_EMISSION_RANGE=2U;
const uint AZURE_CLUSTER_CHARACTER_BLEND_RANGE=3U;
uvec2 azureClusterLightRange(uint cluster,uint receiverRange){
    return clusterHeaderData.clusters[cluster*AZURE_CLUSTER_RECEIVER_RANGE_COUNT+receiverRange];
}

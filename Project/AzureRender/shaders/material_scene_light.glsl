struct SceneLightSample {
    vec3 incoming;
    vec3 direction;
    float distanceSquared;
    float attenuation;
};
SceneLightSample sampleSceneLight(ClusterLight light, vec3 position, bool projectedDistance) {
    vec3 toLight = light.positionRadius.xyz - position;
    if (projectedDistance) toLight = light.directionOuter.xyz * dot(toLight, light.directionOuter.xyz);
    float distanceSquared = dot(toLight, toLight);
    float distanceToLight = sqrt(distanceSquared);
    float lightRadius = max(light.positionRadius.w, .001);
    float attenuation = localLightDistanceWeight(distanceSquared, lightRadius, light.coneType.z, light.coneType.w);
    vec3 pointDirection = toLight / max(distanceToLight, .001);
    if (light.coneType.y > 1.5) {
        pointDirection = -light.directionOuter.xyz;
        attenuation = 1.0;
    } else if (light.coneType.y > .5) {
        float cone = clamp((dot(-pointDirection, light.directionOuter.xyz) - light.directionOuter.w) /
                               max(light.coneType.x - light.directionOuter.w, .000001),
                           0.0, 1.0);
        if (light.coneType.x == light.directionOuter.w)
            cone = step(light.directionOuter.w, dot(-pointDirection, light.directionOuter.xyz));
        attenuation *= cone * cone;
    }
    attenuation *= lightInfluenceBoxWeight(position, light.boxRows[0], light.boxRows[1], light.boxRows[2],
                                           light.boxParameters);
#if defined(AZURE_OBJECT_SHADOW)
    uint shadowIndex = uint(light.boxParameters.w) >> 2U;
    if (shadowIndex != 0U && attenuation > 0.0)
        attenuation *= localShadowVisibility(shadowIndex, position, normalize(worldNormal));
#endif
    return SceneLightSample(toLight, pointDirection, distanceSquared, attenuation);
}

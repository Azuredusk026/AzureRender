vec2 filteredShadowBlockers(vec2 uv, float receiver, ivec2 lo, ivec2 hi, vec2 depthGradient) {
    vec2 extent = vec2(textureSize(AZ_TEX_SHADOW, 0));
    vec2 point = uv * extent - .5;
    ivec2 base = ivec2(floor(point));
    vec2 weight = fract(point);
    vec4 depths = shadowTexelQuad(mainShadowDepth, sharedDepthSampler, base, lo, hi);
    depths -= shadowPlaneQuad(base, lo, hi, uv, extent, depthGradient);
    return shadowBlockerMoments(depths, receiver, weight);
}
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
float sampleCascadeShadow(int cascade, float normalDotLight, vec2 depthGradient, float normalCurvature,
                          vec3 projectedPosition) {
    vec3 p = projectedPosition;
#else
float sampleCascadeShadow(int cascade, float normalDotLight, vec2 depthGradient, float normalCurvature) {
    vec3 p = shadowPositions[cascade].xyz / shadowPositions[cascade].w;
#endif
    vec2 localUv = p.xy * .5 + .5;
    if (p.z <= 0 || p.z >= 1 || any(lessThan(localUv, vec2(0))) || any(greaterThan(localUv, vec2(1)))) return 1.0;
    ivec2 extent = textureSize(AZ_TEX_SHADOW, 0), tile = extent / 2,
          origin = ivec2(cascade % 2, cascade / 2) * tile;
    ivec2 lo = origin + ivec2(1), hi = origin + tile - ivec2(2);
    vec2 uv = (vec2(origin) + localUv * vec2(tile)) / vec2(extent);
    float depthRange = azureLighting.cascadeDepthRanges[cascade];
    bool showcaseShadow = azureSky.skyParameters.w > 0.5;
    float worldTexel = showcaseShadow ? depthRange / 4.1 * 2.0 / float(tile.x)
                                      : azureLighting.cascadeWorldDiameters[cascade] / float(tile.x);
    if (azureSurfaceView.renderingParameters.w < 0.0) {
        int kernel = clamp(int(-azureSurfaceView.renderingParameters.w), 1, 5);
        float radius = max(1.0, float(kernel) - 1.5);
        float planeWeight = shadowReceiverPlaneWeight(normalCurvature, worldTexel * radius);
        vec2 gradient = depthGradient * planeWeight;
        float bias = shadowReceiverBias(normalDotLight, worldTexel);
        // Narrow kernels compare against the receiver plane at every texel.
        // Leave a sub-texel margin for depth quantization on planar receivers.
        if (kernel <= 2) {
            float margin = max(worldTexel * 0.25, depthRange * 4e-6);
            float reliable = planeWeight * smoothstep(0.05, 0.25, normalDotLight);
            bias = mix(bias, min(bias, margin), reliable);
        }
        float receiver = p.z - bias / depthRange;
        return fixedMainShadow(mainShadowDepth, sharedDepthSampler, kernel, uv, receiver, lo, hi, gradient);
    }
    float maximumRadius = clamp(azureSurfaceView.renderingParameters.w, 1.0, 16.0);
    depthGradient *= shadowReceiverPlaneWeight(normalCurvature, worldTexel * maximumRadius);
    float receiver = p.z - shadowReceiverBias(normalDotLight, worldTexel) / depthRange;
    if (showcaseShadow) {
        float depthSum = 0.0;
        float blockerMass = 0.0;
        for (int y = -2; y <= 2; ++y) {
            for (int x = -2; x <= 2; ++x) {
                vec2 offset = vec2(x, y) / vec2(extent);
                float planeOffset = dot(depthGradient, offset);
                vec2 moments = filteredShadowBlockers(uv + offset, receiver + planeOffset, lo, hi, depthGradient);
                depthSum += moments.x - planeOffset * moments.y;
                blockerMass += moments.y;
            }
        }
        float separation = blockerMass > 0.0 ? max(receiver - depthSum / blockerMass, 0.0) * depthRange : 0.0;
        float contactRadius = shadowContactRadius(float(tile.x), maximumRadius);
        float radius =
            clamp(contactRadius + separation * .035 / max(worldTexel, 1e-6), contactRadius, maximumRadius);
        vec2 centre = uv * vec2(extent) - .5;
        ivec2 base = ivec2(floor(centre));
        vec2 fraction = fract(centre);
        int bound = int(ceil(radius + .5));
        float visible = 0.0;
        float totalWeight = 0.0;
        for (int y = -bound; y <= bound; y += 2) {
            for (int x = -bound; x <= bound; x += 2) {
                ivec2 block = base + ivec2(x, y);
                vec4 weights = shadowDiskQuadWeights(vec2(x, y) - fraction, radius);
                float weight = dot(weights, vec4(1.0));
                if (weight <= 0.0) continue;
                vec4 planeDepths =
                    vec4(receiver) + shadowPlaneQuad(block, lo, hi, uv, vec2(extent), depthGradient);
                vec4 depths = shadowTexelQuad(mainShadowDepth, sharedDepthSampler, block, lo, hi);
                visible += dot(weights, step(planeDepths, depths));
                totalWeight += weight;
            }
        }
        return visible / max(totalWeight, 1e-6);
    }
    vec2 centre = uv * vec2(extent) - .5;
    ivec2 base = ivec2(floor(centre));
    vec2 fraction = fract(centre);
    vec2 depthPerTexel = depthGradient / vec2(extent);
    // A full square bounds every possible disk texel, including atlas edges.
    int reach = int(ceil(maximumRadius + .5));
    ivec2 tileLow = clamp(base - ivec2(reach), lo, hi) / 8, tileHigh = clamp(base + ivec2(reach + 1), lo, hi) / 8;
    float minimumDepth = 1, maximumDepth = 0;
    for (int ty = tileLow.y; ty <= tileHigh.y; ++ty)
        for (int tx = tileLow.x; tx <= tileHigh.x; ++tx) {
            vec2 range = shadowBounds.values[ty * (extent.x / 8) + tx];
            minimumDepth = min(minimumDepth, range.x);
            maximumDepth = max(maximumDepth, range.y);
        }
    float planeMargin = (float(reach) + 2.0) * (abs(depthPerTexel.x) + abs(depthPerTexel.y));
    if (receiver + planeMargin <= minimumDepth) return 1.0;
    if (receiver - planeMargin > maximumDepth) return 0.0;
    bool interior = all(greaterThanEqual(base - ivec2(17), lo)) && all(lessThanEqual(base + ivec2(18), hi));
    float sum = 0, blockers = 0;
    // The 25 bilinear footprints integrate exactly to a weighted 6x6 grid.
    // Each texel is fetched once; only the outer rows have fractional mass.
    for (int y = -2; y <= 2; y += 2)
        for (int x = -2; x <= 2; x += 2) {
            vec4 weights = shadowBlockerGridWeights(ivec2(x, y), fraction);
            vec4 plane = interior
                             ? dot(vec2(x, y) - fraction, depthPerTexel) +
                                   vec4(0, depthPerTexel.x, depthPerTexel.y, depthPerTexel.x + depthPerTexel.y)
                             : shadowPlaneQuad(base + ivec2(x, y), lo, hi, uv, vec2(extent), depthGradient);
            vec4 depths = shadowTexelQuad(mainShadowDepth, sharedDepthSampler, base + ivec2(x, y), lo, hi) - plane;
            vec4 mass = (vec4(1) - step(vec4(receiver), depths)) * weights;
            sum += dot(depths, mass);
            blockers += dot(vec4(1), mass);
        }
    float separation = blockers > 0 ? max(receiver - sum / blockers, 0) * depthRange : 0;
    float contactRadius = shadowContactRadius(float(tile.x), maximumRadius);
    float radius = clamp(contactRadius + separation * .035 / max(worldTexel, 1e-6), contactRadius, maximumRadius);
    float visible = 0, totalWeight = 0;
    int bound = int(ceil(radius + .5));
#if defined(AZURE_ORDINARY_EARLY_DEPTH) && defined(AZURE_OPAQUE_SNAPSHOT) && \
    !defined(AZURE_EXTENDED_MATERIAL_LIGHTING) && !defined(AZURE_SHADOW_HISTORY)
    if (azureOrdinaryOpaque && interior) {
        for (int y = -bound; y <= bound; y += 2)
            for (int x = -bound; x <= bound; x += 2) {
                vec4 weights = shadowDiskQuadWeights(vec2(x, y) - fraction, radius);
                vec4 planeDepths =
                    vec4(receiver) +
                    (interior ? dot(vec2(x, y) - fraction, depthPerTexel) +
                                    vec4(0, depthPerTexel.x, depthPerTexel.y, depthPerTexel.x + depthPerTexel.y)
                              : shadowPlaneQuad(base + ivec2(x, y), lo, hi, uv, vec2(extent), depthGradient));
                float weight = dot(weights, vec4(1));
                // Four nonnegative weights with a zero sum contribute zero to both accumulators.
                vec4 depths = textureGather(AZ_TEX_SHADOW, (vec2(base + ivec2(x, y)) + 1.0) / vec2(extent)).wzxy;
                visible += dot(weights, step(planeDepths, depths));
                totalWeight += weight;
            }
        return visible / max(totalWeight, 1e-6);
    }
#endif
    for (int y = -bound; y <= bound; y += 2)
        for (int x = -bound; x <= bound; x += 2) {
            vec4 weights = shadowDiskQuadWeights(vec2(x, y) - fraction, radius);
            vec4 planeDepths =
                vec4(receiver) +
                (interior ? dot(vec2(x, y) - fraction, depthPerTexel) +
                                vec4(0, depthPerTexel.x, depthPerTexel.y, depthPerTexel.x + depthPerTexel.y)
                          : shadowPlaneQuad(base + ivec2(x, y), lo, hi, uv, vec2(extent), depthGradient));
            float weight = dot(weights, vec4(1));
            if (weight <= 0) continue;
            vec4 depths = shadowTexelQuad(mainShadowDepth, sharedDepthSampler, base + ivec2(x, y), lo, hi);
            visible += dot(weights, step(planeDepths, depths));
            totalWeight += weight;
        }
    return visible / max(totalWeight, 1e-6);
}
int azureMainShadowCascade(float depth) {
    if (depth <= azureLighting.cascadeSplits.x) return 0;
    if (azureLighting.cascadeSplits.z == 0.0 || depth <= azureLighting.cascadeSplits.y) return 1;
    return depth <= azureLighting.cascadeSplits.z ? 2 : 3;
}
bool azureHasNextMainCascade(int c) { return c < (azureLighting.cascadeSplits.z == 0.0 ? 1 : 3); }
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
#include "selected_receiver.glsl"
AzureSelectedShadowReceiver selectedShadowReceiver;
float shadowReceiverDepth;
int shadowReceiverCascade;
#else
vec2 shadowReceiverGradients[4];
#endif
float shadowReceiverCurvature;

// Static indices preserve the input locations and the four derivative evaluations.
// All lanes prepare receivers before any material can exit on coverage.
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
#define AZURE_STORE_RECEIVER(index, position, slope) \
    vec2 gradient = slope; \
    if (index == shadowReceiverCascade) { \
        selectedShadowReceiver.currentPosition = position; \
        selectedShadowReceiver.currentGradient = gradient; \
    } \
    if (index == shadowReceiverCascade + 1) { \
        selectedShadowReceiver.nextPosition = position; \
        selectedShadowReceiver.nextGradient = gradient; \
    }
#else
#define AZURE_STORE_RECEIVER(index, position, slope) shadowReceiverGradients[index] = slope;
#endif
#define AZURE_PREPARE_CASCADE(slot) \
    { \
        const int i = slot; \
        vec3 p = shadowPositions[i].xyz / shadowPositions[i].w; \
        vec2 uv = (p.xy * .5 + .5) * .5; \
        vec2 dx = dFdx(uv), dy = dFdy(uv); \
        float zx = dFdx(p.z), zy = dFdy(p.z); \
        float determinant = dx.x * dy.y - dx.y * dy.x; \
        AZURE_STORE_RECEIVER(i, p, abs(determinant) > 1e-12 \
            ? vec2(zx * dy.y - zy * dx.y, zy * dx.x - zx * dy.x) / determinant : vec2(0)) \
    }
void prepareShadowReceiver() {
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
    shadowReceiverDepth = dot(worldPosition - azureView.cameraPosition.xyz, azureView.cameraForward.xyz);
    float depth = shadowReceiverDepth;
    shadowReceiverCascade = azureMainShadowCascade(depth);
    selectedShadowReceiver = azureEmptyShadowReceiver();
#endif
    vec3 receiverNormal = normalize(worldNormal);
    shadowReceiverCurvature = max(length(dFdx(receiverNormal)), length(dFdy(receiverNormal)))
        / max(max(length(dFdx(worldPosition)), length(dFdy(worldPosition))), 1e-6);
    AZURE_PREPARE_CASCADE(0)
    AZURE_PREPARE_CASCADE(1)
    AZURE_PREPARE_CASCADE(2)
    AZURE_PREPARE_CASCADE(3)
}
#undef AZURE_PREPARE_CASCADE
#undef AZURE_STORE_RECEIVER

float sampleShadowMap(float normalDotLight) {
    if (azureLighting.cascadeSplits.x == 0.0) return 1.0;
    // Scene cascades require a directional light owner. Legacy and QA keys supply their own.
    if (AZURE_VIEW_SCENE_LIGHTING && azureLighting.mainLightDirection.w < .5) return 1.0;
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
    float depth = shadowReceiverDepth;
    int c = shadowReceiverCascade;
    float result = sampleCascadeShadow(c, normalDotLight, selectedShadowReceiver.currentGradient,
        shadowReceiverCurvature, selectedShadowReceiver.currentPosition);
#else
    float depth = dot(worldPosition - azureView.cameraPosition.xyz, azureView.cameraForward.xyz);
    int c = azureMainShadowCascade(depth);
    float result = sampleCascadeShadow(c, normalDotLight, shadowReceiverGradients[c], shadowReceiverCurvature);
#endif
    if (azureHasNextMainCascade(c)) {
        float previous = c == 0 ? azureView.clipViewport.x : azureLighting.cascadeSplits[c - 1];
        float blend = smoothstep(mix(previous, azureLighting.cascadeSplits[c], .90), azureLighting.cascadeSplits[c], depth);
        if (blend > 0.0) {
#if defined(AZURE_COMPUTED_MATERIAL_VIEW)
            result = mix(result, sampleCascadeShadow(c + 1, normalDotLight, selectedShadowReceiver.nextGradient,
                shadowReceiverCurvature, selectedShadowReceiver.nextPosition), blend);
#else
            result = mix(result, sampleCascadeShadow(c + 1, normalDotLight, shadowReceiverGradients[c + 1],
                shadowReceiverCurvature), blend);
#endif
        }
    }
    return result;
}

#include "runtime/EnvironmentComponents.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/features/atmosphere/AtmosphereFeature.hpp"
#include "scene/RenderComponentSet.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;

void checkSunPublication() {
    AtmosphereFeature feature;
    SceneFrameData frame;
    auto check = [&](const char* scenario, const AtmosphereComponent* expected) {
        RenderGraph graph;
        RenderGraphBlackboard board;
        feature.prepare(frame);
        feature.declareStagePasses(RenderFeatureStage::ComputePrepass, graph, {}, {}, board);
        const auto* sun = board.find(environmentSun);
        if (expected) {
            if (!sun || sun->direction != expected->sunDirection || sun->irradiance != expected->solarIrradiance)
                throw std::runtime_error(scenario);
        } else {
            if (sun) throw std::runtime_error(scenario);
            feature.declarePasses(graph, {}, {}, board);
            if (board.find(atmosphereLighting) || !graph.passes().empty())
                throw std::runtime_error(scenario);
        }
    };

    check("Missing snapshot published atmosphere", nullptr);
    auto snapshot = std::make_shared<scene::SceneDescription>();
    frame.sceneSnapshot = snapshot;
    snapshot->nodes.emplace_back();
    snapshot->nodes.emplace_back().renderComponents = std::make_shared<scene::RenderComponentSet>();
    check("Missing component published atmosphere", nullptr);

    auto append = [&](AtmosphereComponent air) {
        auto fields = std::make_shared<scene::RenderComponentSet>();
        fields->values.emplace(AtmosphereComponent::kTypeId, air);
        snapshot->nodes.emplace_back().renderComponents = fields;
    };
    append({});
    check("Disabled component published atmosphere", nullptr);
    AtmosphereComponent first;
    first.enabled = true;
    first.sunDirection = {1.F, 0.F, 0.F};
    first.solarIrradiance = {2.F, 3.F, 4.F};
    append(first);
    AtmosphereComponent second;
    second.enabled = true;
    append(second);
    check("Expected first enabled atmosphere", &first);
    snapshot->nodes.clear();
    check("Removed component left a stale sun", nullptr);
}
} // namespace

int main() try {
    checkSunPublication();
    const azurerender::AtmosphereComponent value;
    const azurerender::OceanSurfaceComponent ocean;
    const azurerender::VolumetricCloudComponent clouds;
    return value.enabled || value.planetRadiusMeters != 6360000.F || value.sunDirection[1] != 1.F
        || value.sunDiskRadiusDegrees != .31225355F || ocean.surfaceRoughness != .14F
        || ocean.skyReflectionStrength != 1.F || clouds.shapeScale != 1.F;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

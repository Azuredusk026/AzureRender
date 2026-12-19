#include "scene/RenderBatching.hpp"
#include <stdexcept>
#include <iostream>
using namespace azurerender::scene;
int main() {
    try {
        FrustumPlanes nearView, farView;
        nearView.planes[0] = {1, 0, 0, 0};
        nearView.planes[1] = {-1, 0, 0, 2};
        farView.planes[0] = {1, 0, 0, -8};
        farView.planes[1] = {-1, 0, 0, 10};
        std::vector<SceneInstance> instances(4);
        for (unsigned i = 0; i < 4; ++i) {
            instances[i].sourceIndex = i;
            const float x = i < 2 ? float(i) : float(i + 6);
            instances[i].worldBounds = {{x, 0, 0}, {x + 0.5F, 1, 1}};
        }
        const auto near = visibleInstanceSpans(instances, &nearView);
        const auto far = visibleInstanceSpans(instances, &farView);
        if (near != std::vector<InstanceSpan>{{0, 0, 2}} || far != std::vector<InstanceSpan>{{0, 2, 2}})
            throw std::runtime_error("Each consuming view must select its own contiguous instance spans");
        if (visibleInstanceSpans(instances) != std::vector<InstanceSpan>{{0, 0, 4}})
            throw std::runtime_error("Culling disabled must retain every instance");
        instances[1].model[0] = instances[2].model[0] = -1;
        if (visibleInstanceSpans(instances) != std::vector<InstanceSpan>{{0, 0, 1}, {0, 1, 2}, {0, 3, 1}})
            throw std::runtime_error("A change in winding must split front-facing draws in source order");
        std::vector<InstanceSpan> shadowSpans;
        InstanceSpanBuilder shadow(shadowSpans, InstanceSpanBuilder::Facing::TwoSided);
        shadow.append(instances[0]);
        shadow.append(instances[1]);
        shadow.append(instances[3]);
        if (shadowSpans != std::vector<InstanceSpan>{{0, 0, 2}, {0, 3, 1}})
            throw std::runtime_error(
                "Two-sided shadows merge opposite windings but never bridge culled instances");
        instances[1].model[0] = instances[2].model[0] = 1;
        instances[1].meshKey = 1;
        if (visibleInstanceSpans(instances, &nearView) != std::vector<InstanceSpan>{{0, 0, 1}, {1, 1, 1}})
            throw std::runtime_error("Distinct mesh resources must have distinct draw spans");
        instances[1].worldBounds = {{-5, 0, 0}, {-4, 1, 1}};
        if (visibleInstanceSpans(instances, &nearView) != std::vector<InstanceSpan>{{0, 0, 1}})
            throw std::runtime_error("Hidden gaps must not enter a visible draw span");
        instances[1].meshKey = 0;
        instances[2].worldBounds = instances[0].worldBounds;
        if (visibleInstanceSpans(instances, &nearView) != std::vector<InstanceSpan>{{0, 0, 1}, {0, 2, 1}})
            throw std::runtime_error("A culled source between visible instances must end a draw span");
        instances[0].sourceIndex = UINT32_MAX;
        instances[2].sourceIndex = 0;
        if (visibleInstanceSpans(instances, &nearView).size() != 2)
            throw std::runtime_error("Source index overflow must not join disjoint spans");
        std::cout << "Per-view spans, mesh boundaries, winding and culling bypass passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#include "render/local_shadows/SpotShadow.hpp"
using namespace azurerender;
namespace {
void require(bool value) {
    if (!value) throw std::runtime_error("Spot projection invariant failed");
}
template<class F> void reject(F action) {
    try { action(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Invalid spotlight was accepted");
}
}
int main() {
    RenderLight spot{};
    spot.shape.type = LightKind::Spot;
    spot.radius = 8.F;
    spot.position[0] = 2.F;
    ecs::ObjectShadowComponent cfg;
    std::vector<ObjectShadowPage> pages(1);
    pages.front().page = 1;
    RenderLightGpu gpu{};
    gpu.boxParameters[3]=3;
    local_shadows::append(pages,spot,cfg,gpu);
    require(pages.size()==2 && pages[1].page==0 && gpu.boxParameters[3]==11.F);
    require(!local_shadows::spot(pages[0]) && local_shadows::spot(pages[1]));
    const auto& matrix = pages[1].gpu.worldToUnitShadow;
    auto sample = [&](float distance, float x) {
        const float w = matrix[3]*x-matrix[11]*distance+matrix[15];
        return internal::scaleVector(internal::transformPosition(matrix,{x,0,-distance}),1.F/w);
    };
    require(std::abs(sample(.25F,2)[2])<1.e-5F);
    require(std::abs(sample(8.F,2)[2]-1.F)<1.e-5F);
    require(std::abs(sample(1.F,2)[0]-.5F)<1.e-5F);
    require(std::abs(sample(1.F,3)[0])<1.e-5F);
    require(local_shadows::overlaps(pages[1],{1,1,1},{2,2,2}));
    require(!local_shadows::overlaps(pages[1],{1,9,1},{2,10,2}));
    cfg.atlasPage = 1;
    reject([&]{ local_shadows::append(pages,spot,cfg,gpu); });
    cfg.atlasPage = kObjectShadowCapacity;
    spot.shape.direction = {0,-1,0};
    while (pages.size()<kObjectShadowCapacity) local_shadows::append(pages,spot,cfg,gpu);
    reject([&]{ local_shadows::append(pages,spot,cfg,gpu); });
    spot.shape.type = LightKind::Point;
    reject([&]{ local_shadows::projection(spot,cfg,0); });
}

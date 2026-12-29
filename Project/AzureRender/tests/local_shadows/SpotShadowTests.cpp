#include "render/local_shadows/SpotShadow.hpp"
#include <limits>
using namespace azurerender;
namespace {
void require(bool value) {
    if (!value) throw std::runtime_error("Local shadow projection invariant failed");
}
template<class F> void reject(F action) {
    try { action(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Invalid local shadow was accepted");
}
}
void pointViews() {
    using namespace local_shadows;
    using namespace internal;
    RenderLight source{};
    source.shape.type = LightKind::Point;
    source.radius = 8.F;
    const Vector3 origin = {2.F, -1.F, 3.F};
    for (unsigned i = 0; i < 3; ++i)
        source.position[i] = origin[i];
    ecs::ObjectShadowComponent cfg;
    const auto page = pointProjection(source, cfg, 3);
    require(local(page) && point(page) && !spot(page));
    require(overlaps(page, origin, origin) && !overlaps(page, {2, 9, 3}, {3, 10, 4}));
    const auto same = [](float a, float b) { return std::abs(a - b) < 1.e-5F; };
    for (unsigned face = 0; face < pointFaces; ++face) {
        const auto& basis = pointBasis[face];
        const auto clip = pointFaceMatrix(page, face);
        require(same(dot(cross(basis.right, basis.up), basis.forward), 1.F));
        const auto projected = [&](float x, float y, float distance) {
            auto world = origin;
            for (unsigned i = 0; i < 3; ++i)
                world[i] += basis.right[i] * x + basis.up[i] * y + basis.forward[i] * distance;
            const auto w = clip[3] * world[0] + clip[7] * world[1] + clip[11] * world[2] + clip[15];
            require(same(w, distance));
            const auto pos = scaleVector(transformPosition(clip, world), 1.F / w);
            const auto sample =
                scaleVector(transformPosition(page.gpu.worldToUnitShadow, {x, y, distance}), 1.F / w);
            require(same(.5F * pos[0] + .5F, sample[0]) && same(.5F * pos[1] + .5F, sample[1]) &&
                    same(pos[2], sample[2]));
            return sample;
        };
        require(same(projected(0, 0, .0625F)[2], 0) && same(projected(0, 0, 8)[2], 1));
        const auto corner = projected(2, -2, 2);
        require(corner[0] > .95F && corner[1] < .05F && (1.F - corner[0]) * pointFaceSize > cfg.filterRadiusX + 1 &&
                corner[1] * pointFaceSize > cfg.filterRadiusY + 1);
    }
    cfg.localNear = .2F;
    const auto custom = pointProjection(source, cfg, 0);
    require(same(custom.worldToClip[10] * cfg.localNear + custom.worldToClip[14], 0));
    cfg.localNear = source.radius;
    reject([&] { pointProjection(source, cfg, 0); });
    cfg.localNear = 0;
    std::vector<ObjectShadowPage> pages;
    RenderLightGpu gpu{};
    gpu.boxParameters[3] = 2;
    append(pages, source, cfg, gpu);
    require(pages.size() == 1 && pages[0].page == 0 && gpu.boxParameters[3] == 6.F);
    source.shape.type = LightKind::Spot;
    append(pages, source, cfg, gpu);
    require(pages.size() == 2 && spot(pages[1]) && pages[1].page == 1 && gpu.boxParameters[3] == 10.F);
    reject([&] { pointProjection(source, cfg, 0); });
    reject([&] { pointFaceMatrix(pages[1], 0); });
    source.shape.type = LightKind::Point;
    source.radius = 0;
    reject([&] { append(pages, source, cfg, gpu); });
    require(pages.size() == 2 && gpu.boxParameters[3] == 10.F);
    source.radius = 1;
    source.position[1] = std::numeric_limits<float>::infinity();
    reject([&] { pointProjection(source, cfg, 0); });
}

int main() {
    pointViews();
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
    cfg.localNear = .2F;
    const auto custom = local_shadows::projection(spot, cfg, 0);
    require(std::abs(internal::transformPosition(custom.worldToClip, {2.F,0,-.2F})[2]) < 1.e-5F);
    cfg.localNear = 9;
    reject([&] { local_shadows::projection(spot, cfg, 0); });
    cfg.localNear = 0;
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

#include "render/scene_passes/SceneMaterialTable.hpp"
#include "rhi/NullRhi.hpp"
#include <iostream>
#include <stdexcept>

using namespace azurerender;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class E, class F>
void expect(F action) {
    try { action(); } catch (const E&) { return; }
    throw std::runtime_error("Expected operation to fail");
}

AssetMaterial makeMaterial() {
    AssetMaterial m;
    m.baseColorWidth=m.baseColorHeight=m.normalWidth=m.normalHeight=1;
    m.metallicRoughnessWidth=m.metallicRoughnessHeight=1;
    m.specularEmissiveWidth=m.specularEmissiveHeight=1;
    m.styleMaskWidth=m.styleMaskHeight=m.matcapWidth=m.matcapHeight=1;
    m.hairDataWidth=m.hairDataHeight=1;
    m.baseColorPixels={255,255,255,255};
    m.normalPixels={128,128,255,255};
    m.metallicRoughnessPixels={0,255,0,255};
    m.specularEmissivePixels=m.matcapPixels=m.styleMaskPixels=m.hairDataPixels={0,0,0,255};
    return m;
}
}

int main() try {
    rhi::NullRhi backend;
    auto cache=std::make_shared<SampledTextureCache>(backend.allocator(),backend);
    SceneMaterialTable table;
    table.initialize(cache, SceneMaterialTable::CacheScope::Shared, true);
    table.registerMesh(0, 2);
    table.registerMesh(1, 1);
    table.registerMesh(2, 2);
    check(table.size()==5 && table.slotCount()==47, "Texture count must include shared slots exactly once");
    check(table.range(0).textureBase==2 && table.range(2).textureBase==29, "Texture slot order mismatch");
    check(table.globalIndex(2,1)==4 && table.globalIndex(1,0)==2, "Resource order mismatch");
    expect<std::out_of_range>([&]{ (void)table.globalIndex(0,2); });
    expect<std::out_of_range>([&]{ (void)table.globalIndex(3,0); });
    expect<std::overflow_error>([&]{ table.registerMesh(3,UINT32_MAX); });
    check(table.size()==5, "Failed registration changed the table");
    expect<std::logic_error>([&]{ table.finish(); });
    expect<std::logic_error>([&]{ table.registerMesh(1,1); });
    for (std::size_t i=0;i<table.size();++i) {
        auto m=makeMaterial();
        if (i>0) {
            m.faceSdf.present=true;
            m.faceSdf.width=m.faceSdf.height=1;
            m.faceSdf.pixels={0,0,123,255};
        }
        if (i>1) {
            m.projectedHairRamp.present=true;
            m.projectedHairRamp.parameterWidth=m.projectedHairRamp.parameterHeight=1;
            m.projectedHairRamp.parameterPixels={17,78,99,255};
        }
        if (!i) {
            auto& gpu = static_cast<rhi::NullGpuAllocator&>(backend.allocator());
            gpu.allocationFailureAfter = 0;
            expect<std::bad_alloc>([&]{ table.upload(i,0,m); });
            check(!m.baseColorPixels.empty() && !table.at(i).baseColor.view &&
                  !gpu.statistics().liveImages && !gpu.statistics().liveBuffers, "Failed slot was published");
            gpu.allocationFailureAfter = -1;
            expect<std::out_of_range>([&]{ table.upload(i,9,m); });
        }
        for (unsigned slot=0;slot<9;++slot) table.upload(i,slot,m);
        expect<std::logic_error>([&]{ table.upload(i,0,m); });
        if (i>1) check(!m.faceSdf.pixels.empty() && m.projectedHairRamp.parameterPixels.empty(),
                        "Projected parameters must take priority");
    }
    table.finish();
    table.finish();
    expect<std::logic_error>([&]{ table.registerMesh(3,1); });
    check(!cache->sealed() && table.faceSdfCount()==1, "Shared cache or distance field policy mismatch");
    check(table.at(0).slot(7).view==table.at(0).normal.view &&
          table.at(0).slot(7).sampler==table.at(0).normal.sampler, "Missing distance field fallback");
    check(table.at(1).slot(7).view != table.at(1).normal.view, "Authored distance field was ignored");
    check(table.fallback().view==table.at(0).baseColor.view, "Visibility or outline fallback mismatch");
    const auto images=backend.allocator().statistics().liveImages;
    table.clear();
    check(images>0 && backend.allocator().statistics().liveImages==images, "Shared textures released early");
    cache.reset();
    check(backend.allocator().statistics().liveImages==0, "Cache ownership leak");
    table.initialize(std::make_shared<SampledTextureCache>(backend.allocator(),backend),
                     SceneMaterialTable::CacheScope::Private, false);
    table.registerMesh(0,1);
    auto m=makeMaterial();
    for (unsigned slot=0;slot<9;++slot) table.upload(0,slot,m);
    table.finish();
    check(table.cache().sealed() && table.faceSdfCount()==0, "Private cache sealing or rebuild mismatch");
    table.clear();
    table.clear();
    check(backend.allocator().statistics().liveImages==0, "Private textures leaked");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

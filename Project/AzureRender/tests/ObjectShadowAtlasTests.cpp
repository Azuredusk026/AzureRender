#include "render/ObjectShadowAtlas.hpp"
#include "render/ShadowTileBounds.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<class F> void rejects(F action){bool bad=false;try{action();}catch(const std::exception&){bad=true;}require(bad,"Invalid shadow resource operation accepted");}
void compactLayouts(rhi::NullRhi& backend) {
    const auto live = [&] { return backend.allocator().statistics().liveImages; };
    const auto unit = VkDeviceSize(2) * kObjectShadowTileSize * kObjectShadowTileSize;
    for (unsigned last = 0; last < kObjectShadowCapacity; ++last) {
        ObjectShadowAtlas atlas(backend, true);
        atlas.initialize();
        std::vector<ObjectShadowPage> pages;
        atlas.prepare(4096, pages, false);
        require(live() == 0 && atlas.depthBytes() == 0, "Empty compact layout allocated an image");
        pages.emplace_back().page = last;
        if (last != 0) pages.emplace_back().page = 0;
        atlas.prepare(4096, pages, false);
        const unsigned columns = last == 0 ? 1U : last == 1 ? 2U : 4U;
        const unsigned rows = last >= kObjectShadowColumns ? 2U : 1U;
        const auto extent = atlas.beginDescription().extent;
        require(extent.width == columns * kObjectShadowTileSize && extent.height == rows * kObjectShadowTileSize &&
                atlas.depthBytes() == unit * columns * rows, "Unexpected compact object allocation");
        for (const auto& page : pages) {
            const auto& rect = page.gpu.atlasRect;
            require(rect[0] * extent.width == (page.page % kObjectShadowColumns) * kObjectShadowTileSize &&
                    rect[1] * extent.height == (page.page / kObjectShadowColumns) * kObjectShadowTileSize &&
                    rect[2] * extent.width == kObjectShadowTileSize && rect[3] * extent.height == kObjectShadowTileSize,
                    "Logical shadow page moved or changed resolution");
        }
        const auto image = atlas.image().image;
        atlas.prepare(4096, pages, false);
        require(atlas.image().image == image && live() == 1, "Steady shadow allocation changed");
    }
    for (bool reference : {false, true}) {
        ObjectShadowAtlas atlas(backend, true);
        atlas.initialize();
        std::vector<ObjectShadowPage> pages(1);
        atlas.prepare(4096, pages, false);
        const auto first = atlas.view();
        if (!reference) pages.emplace_back().page = 5;
        rejects([&] { atlas.prepare(2048, pages, reference); });
        require(first == atlas.view() && atlas.depthBytes() == unit && live() == 1, "Failed growth lost slot");
        backend.unavailableSampledFormats.insert(VK_FORMAT_D16_UNORM);
        rejects([&] { atlas.prepare(4096, pages, reference); });
        backend.unavailableSampledFormats.erase(VK_FORMAT_D16_UNORM);
        require(first == atlas.view() && live() == 1, "Unsupported promotion replaced live slot");
        atlas.prepare(4096, pages, reference);
        const auto full = atlas.view();
        require(first != full && live() == 2 && atlas.depthBytes() == ObjectShadowAtlas::kDepthBytes + unit,
                "Growth did not retain the old in-flight image");
        require(pages.front().gpu.atlasRect[2] == .25F && pages.front().gpu.atlasRect[3] == .5F,
                "Full layout retained a compact UV rectangle");
        std::array<VkImageView, 3> bindings{first, full, first};
        atlas.collect(bindings);
        bindings[0] = full;
        atlas.collect(bindings);
        require(live() == 2, "Premature shadow image retirement");
        bindings[2] = full;
        atlas.collect(bindings);
        pages.resize(1);
        atlas.prepare(4096, pages, false);
        require(live() == 1 && atlas.view() == full && atlas.depthBytes() == ObjectShadowAtlas::kDepthBytes,
                "Retired shadow image leaked or repeatedly changed dimensions");
    }
    {
        ObjectShadowAtlas atlas(backend, true);
        atlas.initialize();
        std::vector<ObjectShadowPage> pages(1);
        pages[0].page = kObjectShadowCapacity;
        rejects([&] { atlas.prepare(4096, pages, false); });
        require(live() == 0, "Invalid page duplicated a logical slot");
        pages[0].page = 0;
        pages[0].referenceRaster = true;
        atlas.prepare(4096, pages, false);
        require(atlas.depthBytes() == ObjectShadowAtlas::kDepthBytes, "Reference raster was cropped");
    }
    require(live() == 0, "Compact shadow atlas survived teardown");
}
}
int main(){try{
    rhi::NullRhi backend;
    compactLayouts(backend);
    {
        ObjectShadowAtlas atlas(backend);atlas.initialize();
        require(backend.allocator().statistics().liveImages==0,"Empty object shadow owner must defer its depth image");
        rejects([&]{atlas.initialize();});rejects([&]{atlas.beginDescription();});
        rejects([&]{atlas.ensureImage(2048);});
        atlas.ensureImage(4096);const auto image=atlas.image().image;
        require(atlas.image().width==4096&&atlas.image().height==2048,"Object atlas dimensions differ from bounded page layout");
        const auto pass=atlas.beginDescription();require(pass.clearValues.size()==1&&pass.clearValues[0].depthStencil.depth==1,"Object depth atlas must clear to forward far depth");
        atlas.ensureImage(4096);require(atlas.image().image==image&&backend.allocator().statistics().liveImages==1,"An existing object atlas was allocated twice");
    }
    require(backend.allocator().statistics().liveImages==0,"Object atlas image survived owner destruction");
    backend.unavailableSampledFormats.insert(VK_FORMAT_D16_UNORM);
    {ObjectShadowAtlas atlas(backend);atlas.initialize();rejects([&]{atlas.ensureImage(4096);});}
    require(backend.allocator().statistics().liveImages==0,"Unsupported object depth format mutated image ownership");
    {
        ShadowTileBounds bounds(backend);bounds.initialize({0,0,0,0},VK_NULL_HANDLE,VK_NULL_HANDLE,16,2);
        require(bounds.depthBoundsBytes()==32&&bounds.objectRecordsOffset()==32&&bounds.buffer().size==272,"Object records must have an aligned suffix and a bounded allocation");
        std::memset(bounds.buffer().mapped,0xA5,bounds.buffer().size);
        std::vector<ObjectShadowGpuRecord> records(2);
        records[0].worldToUnitShadow[0] = 3;
        records[1].worldToUnitShadow[0] = 7;
        std::vector<ObjectShadowPage> pages(2);
        for (unsigned i = 0; i < pages.size(); ++i) {
            pages[i].gpu = records[i];
            pages[i].worldToClip[0] = 19;
            pages[i].instanceIndex = 11 + i;
        }
        bounds.writeObjectPages(pages);
        const auto* bytes=static_cast<const unsigned char*>(bounds.buffer().mapped);
        for(unsigned i=0;i<32;++i)require(bytes[i]==0xA5,"Object record upload changed depth bounds");
        ObjectShadowGpuHeader header{};std::memcpy(&header,bytes+32,sizeof(header));
        require(header.version==2&&header.count==2&&header.capacity==2,"Object record header lost version, count or capacity");
        require(std::memcmp(bytes+48,records.data(),224)==0,"Adjacent object records overlap or change payload");
        const std::vector<unsigned char> before(bytes, bytes + bounds.buffer().size);
        pages.push_back({});
        rejects([&] { bounds.writeObjectPages(pages); });
        require(std::memcmp(before.data(), bytes, before.size()) == 0, "Rejected object upload mutated its buffer");
        pages.resize(1);
        bounds.writeObjectPages(pages);
        std::memcpy(&header, bytes + 32, sizeof(header));
        require(header.count == 1 && !std::memcmp(bytes + 48, records.data(), sizeof(records.front())),
                "Shrinking an upload must retain the active object");
        const auto emptyTail = [&](std::size_t start) {
            return std::all_of(bytes + start, bytes + bounds.buffer().size, [](auto byte) { return byte == 0; });
        };
        require(emptyTail(48 + sizeof(records.front())), "Short upload retained a previous object");
        bounds.writeObjectPages({});
        std::memcpy(&header, bytes + 32, sizeof(header));
        require(header.count == 0 && emptyTail(48), "Empty object upload retained stale records");
    }
    {ShadowTileBounds bounds(backend);bounds.initialize({0,0,0,0},VK_NULL_HANDLE,VK_NULL_HANDLE,8,1);require(bounds.objectRecordsOffset()==16,"Odd tile counts require explicit suffix alignment");}
    require(backend.allocator().statistics().liveBuffers==0,"Object record buffer survived owner destruction");
    std::cout<<"Object depth ownership, deferred allocation and bounded record suffix passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

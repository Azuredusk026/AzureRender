#include "render/RenderGraph.hpp"
#include <array>
#include <cstdlib>
#include <cstdio>
using namespace azurerender;
namespace {
unsigned checks = 0;
void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "graph assertion at %d\n", line);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(x) check((x), __LINE__)
VkImage image(unsigned number) {
    return reinterpret_cast<VkImage>(static_cast<std::uintptr_t>(number));
}
rhi::ImageBarrierDesc depth() {
    rhi::ImageBarrierDesc state{};
    state.image = image(1);
    state.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    return state;
}
void rejectHistory() {
    RenderGraph g;
    const auto id = g.importImage("shadow", depth());
    CHECK(!g.retainDepthHistory(id, image(1), 0));
    CHECK(!g.retainDepthHistory(id, image(1), 23));
    g.offerDepthHistory(id, 23);
    CHECK(!g.retainDepthHistory(id, image(1), 22));
    CHECK(!g.retainDepthHistory(id, image(2), 23));
    auto other = depth();
    other.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    const auto color = g.importImage("color", other);
    g.offerDepthHistory(color, 23);
    CHECK(!g.retainDepthHistory(color, image(1), 23));
    const auto a = g.addPass("writer");
    g.attachment(a, id, RenderGraphUsage::DepthAttachment, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    CHECK(!g.retainDepthHistory(id, image(1), 23));
    CHECK(g.resources()[id].initial.newLayout == VK_IMAGE_LAYOUT_UNDEFINED);
    const auto sampled = g.importImage("read", depth());
    g.offerDepthHistory(sampled, 23);
    g.use(a, sampled, RenderGraphUsage::Sampled, false);
    CHECK(!g.retainDepthHistory(sampled, image(1), 23));
}
void verifyAlias(bool write, bool alias) {
    RenderGraph g;
    auto state = depth();
    state.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    const auto id = g.importImage("shadow", state);
    g.offerDepthHistory(id, 13);
    if (!alias) state.image = image(2);
    const auto other = g.importImage("second-import", state);
    const auto pass = g.addPass("prior-use");
    if (write)
        g.attachment(pass, other, RenderGraphUsage::DepthAttachment, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    else
        g.use(pass, other, RenderGraphUsage::ComputeSampled, false);
    CHECK(g.retainDepthHistory(id, image(1), 13) == !alias);
    const auto& initial = g.resources()[id].initial;
    CHECK(initial.newLayout == (alias ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL));
    if (!alias) CHECK(initial.dstStageMask & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
}
void retained(bool split) {
    RenderGraph g;
    const auto id = g.importImage("shadow", depth());
    g.offerDepthHistory(id, 13);
    CHECK(g.retainDepthHistory(id, image(1), 13));
    CHECK(!g.retainDepthHistory(id, image(1), 13));
    const auto shadow = g.addCommandPass("character-shadow", [](rhi::ICommandRecorder&){});
    g.use(shadow,id,RenderGraphUsage::Sampled,false);
    const auto bounds = g.addCommandPass("shadow-tile-bounds", [](rhi::ICommandRecorder&){});
    if (split) g.setQueue(bounds,RenderGraphQueue::AsyncCompute);
    g.use(bounds,id,RenderGraphUsage::ComputeSampled,false);
    g.dependsOn(bounds,shadow);
    const auto opaque = g.addCommandPass("character-opaque-depth", [](rhi::ICommandRecorder&){});
    const auto main = g.addCommandPass("character-main", [](rhi::ICommandRecorder&){});
    g.dependsOn(main,opaque);
    g.dependsOn(main,bounds);
    g.use(main,id,RenderGraphUsage::Sampled,false);
    for (unsigned i=0; i<6; ++i) {
        auto state = depth();
        state.image = image(10+i);
        const bool isDepth = i == 2;
        if (!isDepth) state.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        state.newLayout = isDepth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL :
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        state.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        state.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        const auto input = g.importImage("attachment-"+std::to_string(i),state);
        g.use(opaque,input,RenderGraphUsage::Sampled,false);
        g.use(main,input,RenderGraphUsage::Sampled,false);
    }
    std::string error;
    CHECK(g.compile(error,0,split?2:0));
    CHECK(g.usesComputeQueue()==split);
    CHECK(g.executionOrder().size()==4);
    CHECK(g.passes()[opaque].writes.empty() && g.passes()[shadow].writes.empty());
    CHECK(!g.passes()[opaque].graphicsPass && !g.passes()[shadow].graphicsPass);
    CHECK(g.barriers().size()==15);
    for (const auto& b : g.barriers()) {
        CHECK(b.image.oldLayout == b.image.newLayout);
        CHECK(b.image.oldLayout != VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK(b.image.dstAccessMask == VK_ACCESS_SHADER_READ_BIT);
        if (b.pass == shadow) {
            CHECK(b.image.srcAccessMask & VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            CHECK(b.image.srcStageMask & VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
        }
        if (b.pass == bounds) CHECK(b.image.dstStageMask == VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }
}
}
int main() {
    rejectHistory();
    for (bool write : {false, true})
        for (bool alias : {false, true}) verifyAlias(write, alias);
    retained(false);
    retained(true);
    std::printf("graph checks=%u slots=6 queues=single,split\n",checks);
}

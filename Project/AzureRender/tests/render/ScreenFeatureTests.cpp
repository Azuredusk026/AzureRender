#include "render/features/screen_effects/DisplayBindings.hpp"
#include "render/RenderSettings.hpp"
#include "render/RenderTargetPool.hpp"
#include "rhi/NullRhi.hpp"

#include <iostream>
#include <stdexcept>

using namespace azurerender;
namespace {
void require(bool condition, const char* error) {
    if (!condition) throw std::runtime_error(error);
}

void checkBindings(rhi::NullRhi& backend, const char* path) {
    RenderTargetPool targets(backend, backend.allocator(),
        {{48, 32}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM}, 1);
    const auto& target = targets.at(0);
    const auto layout = DisplayBindings::createLayout(backend);
    const auto sampler = backend.createSampler({});
    const DisplayImages images{target, sampler, target.depthView, sampler, nullptr, nullptr, 0};
    const auto live = [&] { return backend.allocator().statistics().liveImages; };
    const auto original = live();
    {
        DisplayBindings bindings(backend, layout, 2);
        bindings.prepare(0, images, {}, {});
        const auto first = bindings.descriptor(0, false);
        const auto firstBloom = bindings.descriptor(0, true);
        require(first && first != firstBloom && live() == original + 1, "Two display modes share one LUT");
        backend.descriptorImageWrites.clear();
        ColorGradingLutSettings sunset;
        sunset.asset = path;
        bindings.prepare(1, images, {}, sunset);
        require(live() == original + 2, "The submitted slot must retain its LUT");
        for (auto& write : backend.descriptorImageWrites)
            require(write.set != first && write.set != firstBloom, "Overwrote a submitted descriptor");
        bindings.prepare(0, images, {}, sunset);
        require(live() == original + 1, "Release the old LUT after its last reader");
        const auto current = bindings.lut().view();
        sunset.asset += ".missing";
        bool failed = false;
        try { bindings.prepare(1, images, {}, sunset); }
        catch (const std::exception&) { failed = true; }
        require(failed && current == bindings.lut().view(), "Failed replacement preserves the published LUT");
    }
    require(live() == original, "Display bindings leaked images");
    backend.destroySampler(sampler);
    backend.destroyDescriptorSetLayout(layout);
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected a color grading asset");
    rhi::NullRhi backend;
    checkBindings(backend, argv[1]);
    const auto stats = backend.allocator().statistics();
    require(!stats.liveImages && !stats.liveBuffers, "View targets leaked");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

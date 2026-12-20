#include "render/DepthPyramid.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <iostream>
using namespace azurerender;
void require(bool value) {
    if (!value) throw std::runtime_error("Depth pyramid contract failed");
}
template <class F> void rejects(F op) {
    bool failed = false;
    try {
        op();
    } catch (const std::exception&) {
        failed = true;
    }
    require(failed);
}
int main() try {
    rhi::NullRhi backend;
    std::vector<char> code(20);
    code[0] = 3;
    code[1] = 2;
    code[2] = 35;
    code[3] = 7;
    rejects([&] { DepthPyramidGpu p(backend, {0, 9}, 4, 2, code); });
    rejects([&] { DepthPyramidGpu p(backend, {17, 9}, 6, 2, code); });
    rejects([&] { DepthPyramidGpu p(backend, {8192, 8192}, 14, 2, code); });
    backend.unavailableStorageFormats.insert(VK_FORMAT_R32_SFLOAT);
    rejects([&] { DepthPyramidGpu p(backend, {17, 9}, 4, 2, code); });
    backend.unavailableStorageFormats.clear();
    {
        DepthPyramidGpu p(backend, {17, 9}, 4, 2, code);
        rhi::NullCommandRecorder commands;
        const auto calls = [&](const char* name) {
            return std::count_if(backend.calls.begin(), backend.calls.end(),
                                 [&](const auto& call) { return call.name == name; });
        };
        if (calls("createShaderModule") != 1 || calls("destroyShaderModule") != 1 ||
            calls("createComputePipeline") != 1 || calls("destroyPipeline") != 0)
            throw std::runtime_error("The live depth pyramid must retain only its compiled pipeline");
        require(p.output(0).view != p.output(1).view);
        const auto borrowed = reinterpret_cast<VkImageView>(999);
        rejects([&] { p.record(commands, 0, VK_NULL_HANDLE, DepthReduction::Minimum); });
        rejects([&] { p.record(commands, 0, p.output(1).view, DepthReduction::Minimum); });
        rejects([&] { p.record(commands, 0, borrowed, static_cast<DepthReduction>(99)); });
        rejects([&] { p.record(commands, 0, borrowed, DepthReduction::Minimum, {0, 18}); });
        rejects([&] { p.record(commands, 0, borrowed, DepthReduction::Minimum, {40, 18}); });
        rejects([&] { p.record(commands, 0, borrowed, DepthReduction::Minimum, {9000, 18}); });
        rejects([&] {
            p.record(commands, 0, borrowed, DepthReduction::Minimum, {}, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        });
        require(commands.calls.empty());
        p.record(commands, 0, borrowed, DepthReduction::Minimum);
        p.record(commands, 1, borrowed, DepthReduction::Maximum);
        p.record(commands, 0, borrowed, DepthReduction::Minimum, {35, 19});
        p.record(commands, 0, borrowed, DepthReduction::Maximum, {},
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        bool depthLayout = false;
        for (const auto& write : backend.descriptorImageWrites)
            depthLayout |= write.binding == 0 && write.view == borrowed &&
                           write.layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        require(depthLayout);
        require(!commands.calls.empty());
    }
    require(!backend.allocator().statistics().liveBuffers && !backend.allocator().statistics().liveImages);
    std::cout << "PASS: depth bounds, capabilities, aliases, slots and retirement\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

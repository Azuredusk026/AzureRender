#include "render/graph/RenderGraphSnapshot.hpp"

#include <iostream>
#include <string>
#include <string_view>

using namespace azurerender;

int main(int argc, char** argv) {
    const bool split = argc == 2 && std::string_view(argv[1]) == "--split-queues";
    if (argc != 1 && !split) {
        std::cerr << "Usage: AzureGraphExample [--split-queues]\n";
        return 2;
    }

    // Compile declarations only. Both buffers have the same storage requirements.
    RenderGraph graph;
    const auto tiles = graph.createTransientBuffer("light tiles", 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto histogram = graph.createTransientBuffer("histogram", 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto color = graph.addResource("shaded color");

    const auto bin = graph.addCommandPass("bin lights", [](auto&) {});
    graph.use(bin, tiles, RenderGraphUsage::Storage, true);
    graph.setQueue(bin, RenderGraphQueue::AsyncCompute);

    const auto inspect = graph.addPass("inspect tiles");
    graph.use(inspect, tiles, RenderGraphUsage::Storage, false);

    const auto shade = graph.addPass("shade");
    graph.use(shade, tiles, RenderGraphUsage::FragmentStorage, false);
    graph.write(shade, color);

    const auto meter = graph.addPass("measure exposure");
    graph.read(meter, color);
    graph.use(meter, histogram, RenderGraphUsage::Storage, true);
    graph.markOutput(histogram);

    // Family numbers are inputs to the scheduler, no Vulkan device is opened.
    std::string error;
    if (!graph.compile(error, 0, split ? 1 : 0)) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto plan = graph.snapshot();
    for (const auto id : plan.executionOrder)
        std::cout << *plan.passes[id].position << "  " << plan.passes[id].name << '\n';
    for (const auto& pass : plan.passes)
        if (!pass.position) std::cout << "-  " << pass.name << " (culled)\n";
    for (const auto& r : plan.resources)
        if (r.slot) std::cout << "slot " << *r.slot << "  " << r.name << " [" << *r.firstUse << ", "
                              << *r.lastUse << "]\n";

    const auto& input = plan.resources[tiles];
    const auto& output = plan.resources[histogram];
    const bool shared = input.slot && output.slot && input.slot == output.slot;
    if (plan.passes[inspect].position || plan.splitQueues != split || shared == split ||
        !input.slot || !output.slot || plan.executionOrder.size() != 3) {
        std::cerr << "Unexpected culling or transient allocation plan\n";
        return 1;
    }
}

#include "render/BloomPyramid.hpp"
#include "render/features/bloom/ProgressiveBloom.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace azurerender;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template <class F> void rejects(F op) {
    try { op(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Invalid bloom request was accepted");
}

void layouts() {
    for (unsigned levels = 2; levels <= BloomLayout::maxLevels; ++levels) {
        for (const float spread : {0.F, .357F, .807F, 1.F}) {
            const auto step = bloomLevelSpread(spread, levels, true);
            require(std::abs(std::pow(step, levels - 1U) - spread) < 1.e-6, "Wide scatter depends on mip count");
            require(bloomLevelSpread(spread, levels, false) == spread, "Per-level scatter changed");
        }
    }
    rejects([] { (void)bloomLevelSpread(std::numeric_limits<float>::quiet_NaN(), 4, true); });
    const auto size = bloomLayout({883, 497}, 5, 3);
    require(size.base.width == 448 && size.base.height == 256, "Odd raster padding");
    require(size.extent(4).width == 28 && size.extent(4).height == 16, "Coarsest texture footprint");
    rejects([&] { (void)size.extent(5); });
    rejects([] { (void)bloomLayout({}, 4, 2); });
    rejects([] { (void)bloomLayout({16, 16}, 0, 1); });
    rejects([] { (void)bloomLayout({16, 16}, 7, 1); });
    rejects([] { (void)bloomLayout({8193, 16}, 2, 1); });
    rejects([] { (void)bloomLayout({16, 16}, 3, 0); });
    rejects([] { (void)bloomLayout({16, 16}, 3, 9); });
    for (unsigned w : {1U, 2U, 3U, 31U, 128U, 883U, 1920U, 8192U})
        for (unsigned h : {1U, 3U, 7U, 128U, 497U, 720U, 1080U, 8191U})
            for (unsigned levels = 1; levels <= 6; ++levels) {
                const auto plan = bloomLayout({w, h}, levels, 2);
                require(plan.levels >= 1 && plan.levels <= levels, "Level cap");
                VkDeviceSize texels = 0;
                for (unsigned i = 0; i < plan.levels; ++i) {
                    auto extent = plan.extent(i);
                    require((extent.width << (i + 1)) == 2 * plan.base.width &&
                            (extent.height << (i + 1)) == 2 * plan.base.height, "Complete mip chain");
                    require((extent.width << (i + 1)) >= w && (extent.height << (i + 1)) >= h,
                            "Every edge pixel must contribute");
                    texels += VkDeviceSize(extent.width) * extent.height;
                }
                require(plan.bytes == texels * 16, "FP16 storage for two distinct slots");
            }
}

constexpr VkDeviceSize budget = 64ULL * 1024 * 1024;

void progressive() {
    using Mode = BloomReconstruction;
    using Plan = ProgressiveBloomPlan;
    const auto fast = Plan::build({1280, 720}, 6, 2, Mode::ProgressiveWide, 1);
    require(fast.levels == 4 && fast.steps.size() == 13, "Four levels, separable blur and three merges");
    const VkExtent2D expected[] = {{588, 330}, {147, 82}, {36, 20}, {9, 5}};
    for (unsigned i = 0; i < fast.levels; ++i) {
        const auto& step = fast.steps[i * 3];
        require(step.extent.width == expected[i].width && step.extent.height == expected[i].height,
                "Progressive width and reference aspect");
    }
    for (auto mode : {Mode::Progressive, Mode::ProgressiveWide})
        for (unsigned levels = 1; levels <= 6; ++levels)
            for (auto size : {VkExtent2D{1, 1}, {3, 5}, {127, 253}, {1921, 1081}, {8192, 8192}}) {
                const auto plan = Plan::build(size, levels, 3, mode, 10);
                const auto end = plan.steps.back().extent;
                require(end.width == (size.width + 1) / 2 && end.height == (size.height + 1) / 2,
                        "Odd edges match the display sampler");
                require(plan.steps.size() == plan.levels * 4 - 3 && plan.levels <= levels, "Bounded work");
                VkDeviceSize bytes = 0;
                for (unsigned i = 0; i < plan.steps.size(); ++i) {
                    const auto& s = plan.steps[i];
                    require(s.extent.width && s.extent.height && (i ? s.source < i : s.source == Plan::scene),
                            "Read existing, nonempty sources");
                    require(s.operation == Plan::Operation::Combine ? s.detail < s.source : s.detail == Plan::scene,
                            "Only a merge samples fine detail");
                    bytes += VkDeviceSize(s.extent.width) * s.extent.height * 24;
                }
                require(bytes == plan.bytes, "Budget includes every intermediate");
            }
    rejects([] { (void)Plan::build({128, 64}, 6, 2, Mode::Normalized, 1); });
    rejects([] { (void)Plan::build({128, 64}, 6, 2, Mode::Progressive, 11); });
    rejects([] { (void)Plan::build({128, 64}, 6, 0, Mode::Progressive, 1); });

    rhi::NullRhi backend;
    auto& allocator = static_cast<rhi::NullGpuAllocator&>(backend.allocator());
    std::vector<char> code(20);
    code[0] = 3; code[1] = 2; code[2] = 35; code[3] = 7;
    const std::vector<VkImageView> sources{reinterpret_cast<VkImageView>(2001), reinterpret_cast<VkImageView>(2002)};
    const auto make = [&](VkDeviceSize limit) {
        return ProgressiveBloom(backend, fast.source, 6, limit, sources, code, Mode::ProgressiveWide, 1);
    };
    rejects([&] { make(fast.bytes - 1); });
    for (int failure : {0, 12, 13, 25}) {
        allocator.allocationFailureAfter = failure;
        rejects([&] { make(budget); });
        require(!allocator.statistics().liveImages, "Rollback partially constructed levels and slots");
    }
    allocator.allocationFailureAfter = -1;
    backend.descriptorImageWrites.clear();
    {
        const auto chain = make(budget);
        require(chain.view(0) && chain.view(0) != chain.view(1) && chain.sampler(), "Independent materialized outputs");
        require(chain.allocatedBytes() == allocator.statistics().liveImageBytes, "Allocation accounting");
        for (unsigned i = 0; i < sources.size(); ++i) {
            RenderGraph graph;
            rhi::ImageBarrierDesc hdr;
            hdr.image = reinterpret_cast<VkImage>(std::uintptr_t(4001 + i));
            hdr.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            hdr.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            hdr.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            const auto input = graph.importImage("hdr", hdr, sources[i]);
            rejects([&] { (void)chain.schedule(graph, 1 - i, input, 1, 0, .5F); });
            rejects([&] { (void)chain.schedule(graph, i, input, 1, 0, std::numeric_limits<float>::quiet_NaN()); });
            require(graph.passes().empty(), "Failure before publishing a partial graph");
            const auto result = chain.schedule(graph, i, input, 1.21F, 0, .3713F);
            const auto grade = graph.addPass("display", [] {});
            result.sample(graph, grade);
            graph.markSideEffect(grade);
            std::string error;
            if (!graph.compile(error)) throw std::runtime_error(error);
            require(result.count == 1 && graph.imageView(result.images[0]) == chain.view(i) &&
                    graph.executionOrder().size() == 14, "One output with complete graph dependencies");
            rhi::NullCommandRecorder cmd;
            graph.execute(&cmd);
            require(std::count_if(cmd.calls.begin(), cmd.calls.end(),
                    [](const auto& c) { return c.name == "dispatch"; }) == 13, "Record each stage once");
        }
        require(backend.descriptorImageWrites.size() == 78, "No descriptor writes while recording");
    }
    require(!allocator.statistics().liveImages && !allocator.statistics().liveBuffers, "Progressive bloom released");
}

void resources() {
    rhi::NullRhi backend;
    auto& allocator = static_cast<rhi::NullGpuAllocator&>(backend.allocator());
    std::vector<char> code(20);
    code[0] = 3; code[1] = 2; code[2] = 35; code[3] = 7;
    const std::vector<VkImageView> inputs{reinterpret_cast<VkImageView>(1001), reinterpret_cast<VkImageView>(1002)};
    constexpr VkExtent2D size{883, 497};
    const auto make = [&] { BloomPyramid pyramid(backend, size, 5, budget, inputs, code); };
    rejects([&] { BloomPyramid p(backend, size, 5, budget, {VK_NULL_HANDLE}, code); });
    rejects([&] { BloomPyramid p(backend, size, 5, 128, inputs, code); });
    rejects([&] { BloomPyramid p(backend, size, 5, budget, inputs, {}); });
    backend.unavailableStorageFormats.insert(VK_FORMAT_R16G16B16A16_SFLOAT);
    rejects(make);
    backend.unavailableStorageFormats.clear();
    backend.unavailableSampledFormats.insert(VK_FORMAT_R16G16B16A16_SFLOAT);
    rejects(make);
    backend.unavailableSampledFormats.clear();
    backend.supportedSamples = VK_SAMPLE_COUNT_4_BIT;
    rejects(make);
    backend.supportedSamples = VK_SAMPLE_COUNT_1_BIT;
    backend.shaderModuleFailureAfter = 0;
    rejects(make);
    for (int failure = 0; failure < 2; ++failure) {
        allocator.allocationFailureAfter = failure;
        rejects(make);
        require(!allocator.statistics().liveImages, "Partial bloom allocation retained an image");
    }
    allocator.allocationFailureAfter = -1;
    backend.descriptorImageWrites.clear();
    {
        BloomPyramid pyramid(backend, size, 5, budget, inputs, code);
        require(pyramid.view(0) && pyramid.view(0) != pyramid.view(1) && pyramid.sampler(), "Distinct frame slots");
        require(pyramid.allocatedBytes() == allocator.statistics().liveImageBytes, "Allocator accounting");
        require(backend.descriptorImageWrites.size() == 20, "Each mip has two immutable bindings");
        for (unsigned i = 0; i < 2; ++i) {
            RenderGraph graph;
            rhi::ImageBarrierDesc hdr;
            hdr.image = reinterpret_cast<VkImage>(std::uintptr_t(2001 + i));
            hdr.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            hdr.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            hdr.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            const auto scene = graph.importImage("hdr", hdr, inputs.at(i));
            rejects([&] { (void)pyramid.schedule(graph, 2, scene, 0.F); });
            rejects([&] { (void)pyramid.schedule(graph, 1 - i, scene, 1.F); });
            rejects([&] { (void)pyramid.schedule(graph, i, scene, 1.F, 0.F, static_cast<BloomExtraction>(99)); });
            rejects([&] {
                (void)pyramid.schedule(graph, i, scene, 1.F, 0.F, BloomExtraction::PerChannel,
                                       static_cast<BloomReduction>(99));
            });
            for (float f : {-1.F, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
                rejects([&] { (void)pyramid.schedule(graph, i, scene, f); });
            require(graph.passes().empty(), "Rejected input must not partially populate the graph");
            const auto chain = pyramid.schedule(graph, i, scene, 1.05F);
            const auto grade = graph.addPass("grade", [] {});
            chain.sample(graph, grade);
            graph.markSideEffect(grade);
            std::string error;
            if (!graph.compile(error)) throw std::runtime_error(error);
            require(chain.count == 5 && graph.executionOrder().size() == 6, "All levels reach grading");
            for (unsigned level = 0; level < chain.count; ++level) {
                const auto sample = std::find_if(graph.barriers().begin(), graph.barriers().end(), [&](const auto& b) {
                    return b.pass == grade && b.resource == chain.images[level];
                });
                require(sample != graph.barriers().end() && sample->image.baseMipLevel == level &&
                        sample->image.mipLevels == 1 && sample->image.newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        "Grading requires every mip in a sampled layout");
            }
            rhi::NullCommandRecorder commands;
            graph.execute(&commands);
            for (const auto* name : {"pushConstants", "dispatch"})
                require(std::count_if(commands.calls.begin(), commands.calls.end(),
                    [&](const auto& call) { return call.name == name; }) == 5, "Each level must be recorded");
        }
        require(backend.descriptorImageWrites.size() == 20, "Recording must not change descriptors");
    }
    require(!allocator.statistics().liveImages && !allocator.statistics().liveBuffers, "All bloom storage released");
}
} // namespace

int main() try {
    layouts();
    resources();
    progressive();
    std::cout << "Progressive bloom: 60 layouts, 4 failure points, 2 frame slots and 26 dispatches passed\n";
    std::cout << "PASS: 384 layouts, odd edges, budgets, failures, view slots and graph barriers\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

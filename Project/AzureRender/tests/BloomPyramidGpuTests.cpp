#include "render/BloomPyramid.hpp"
#include "render/ComputePass.hpp"
#include "resources/BinaryFile.hpp"
#include "support/VulkanComputeFixture.hpp"
#include "support/ComputeTexture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
using namespace azurerender;
using Pixel = std::array<float, 4>;

void require(bool value, const char* what) {
    if (!value) throw std::runtime_error(what);
}

std::vector<float> signal(VkExtent2D size, unsigned slot) {
    std::vector<float> values;
    for (unsigned y = 0; y < size.height; ++y) {
        for (unsigned x = 0; x < size.width; ++x) {
            const bool impulse = size.width == 65 && x / 2 == 10 && y / 2 == 10;
            const bool corner = x + 1 == size.width && y + 1 == size.height;
            const float pulse = impulse ? 50.F : (corner ? 4.F : 0.F);
            values.insert(values.end(), {slot ? 2.F : 0.F, pulse, float((x * 31 + y * 7 + slot) % 23) / 8.F, 1.F});
        }
    }
    return values;
}

// Independent scalar oracle. Accumulate all four channels, including the
// weighted peak itself, separately from the normalising weight.
Pixel weightedReference(const Pixel* image, VkExtent2D size, unsigned x, unsigned y, bool wide) {
    Pixel result{};
    float total = 0.F;
    const auto sample = [&](float dx, float dy, float weight) {
        const float u = 2.F * x + .5F + dx, v = 2.F * y + .5F + dy;
        const int i = int(std::floor(u)), j = int(std::floor(v));
        Pixel tap{};
        for (int b : {j, j + 1}) {
            for (int a : {i, i + 1}) {
                const auto row = std::clamp(b, 0, int(size.height) - 1);
                const auto col = std::clamp(a, 0, int(size.width) - 1);
                const float contribution = (1.F - std::abs(u - a)) * (1.F - std::abs(v - b));
                for (unsigned c = 0; c < 4; ++c)
                    tap[c] += image[row * size.width + col][c] * contribution;
            }
        }
        weight /= 1.F + tap[3];
        total += weight;
        for (unsigned c = 0; c < 4; ++c) result[c] += weight * tap[c];
    };
    for (float a : {-1.F, 1.F}) {
        if (wide) {
            sample(a * 2.F, 0.F, 3.F);
            sample(0.F, a * 2.F, 3.F);
        }
        for (float b : {-1.F, 1.F}) {
            sample(a * .75F, b * .75F, 4.F);
            if (wide) sample(a * 2.F, b * 2.F, 1.F);
        }
    }
    for (auto& component : result) component /= total;
    return result;
}

std::vector<Pixel> reference(const std::vector<float>& input, const BloomLayout& layout, float threshold,
                             bool wide, bool peakWeighted, bool karis) {
    std::vector<Pixel> result;
    VkExtent2D prior = layout.source;
    std::size_t start = 0;
    for (unsigned level = 0; level < layout.levels; ++level) {
        const auto size = layout.extent(level);
        const std::size_t next = result.size();
        for (unsigned y = 0; y < size.height; ++y) {
            for (unsigned x = 0; x < size.width; ++x) {
                if (karis && level) {
                    result.push_back(weightedReference(result.data() + start, prior, x, y, wide));
                    continue;
                }
                Pixel pixel{0.F, 0.F, 0.F, karis ? 0.F : 1.F};
                // Evaluate the separable tent on scalar samples without using the device's bilinear filter.
                constexpr float kernel[] = {1.F / 8, 3.F / 8, 3.F / 8, 1.F / 8};
                const int radius = !level ? 0 : wide ? 2 : 1;
                for (int dy = -radius; dy < 2 + radius; ++dy) {
                    for (int dx = -radius; dx < 2 + radius; ++dx) {
                        const auto i = std::clamp(int(2 * x) + dx, 0, int(prior.width) - 1);
                        const auto j = std::clamp(int(2 * y) + dy, 0, int(prior.height) - 1);
                        const auto index = unsigned(j) * prior.width + unsigned(i);
                        if (level) {
                            const auto tap = [&](int d) { return d < -1 || d > 2 ? 0.F : kernel[d + 1]; };
                            float weight = tap(dx) * tap(dy);
                            if (wide) {
                                // The eight outer samples each average a disjoint 2x2 cell.
                                const int axes = int(dx < 0 || dx > 1) + int(dy < 0 || dy > 1);
                                weight = weight * .5F + (axes == 2 ? 1.F : axes == 1 ? 3.F : 0.F) / 128.F;
                            }
                            for (unsigned c = 0; c < 3; ++c) pixel[c] += result.at(start + index)[c] * weight;
                        } else {
                            const float peak = std::max({input[index*4], input[index*4+1], input[index*4+2]});
                            if (karis) pixel[3] += .25F * peak;
                            for (unsigned c = 0; c < 3; ++c) {
                                const float value = input.at(index * 4 + c);
                                const auto excess = peakWeighted ? value * (1.F - threshold / std::max(peak, threshold))
                                                                 : std::max(0.F, value - threshold);
                                pixel[c] += .25F * excess;
                            }
                        }
                    }
                }
                result.push_back(pixel);
            }
        }
        start = next;
        prior = size;
    }
    return result;
}

struct Readback {
    explicit Readback(rhi::IRhi& backend) : rhi(backend) {}
    ~Readback() {
        if (pipeline) rhi.destroyPipeline(pipeline);
        if (layout) rhi.destroyPipelineLayout(layout);
        if (pool) rhi.destroyDescriptorPool(pool);
        if (bindings) rhi.destroyDescriptorSetLayout(bindings);
        for (auto& out : results) if (out.buffer) rhi.allocator().destroyBuffer(out);
    }
    Readback(const Readback&) = delete;
    Readback& operator=(const Readback&) = delete;

    void prepare(const BloomPyramid& pyramid, const std::vector<char>& module) {
        bindings = rhi.createDescriptorSetLayout({
            {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}});
        pool = rhi.createDescriptorPool({{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}}, 2});
        sets = rhi.allocateDescriptorSets(pool, bindings, 2);
        layout = rhi.createPipelineLayout(bindings, nullptr);
        pipeline = createComputePipelineFromCode(rhi, layout, module, {});
        const auto size = pyramid.layout();
        const auto bytes = size.bytes / (2 * 8) * sizeof(Pixel);
        for (unsigned i = 0; i < 2; ++i) {
            results[i] = rhi.allocator().createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            rhi.writeDescriptorImage({sets.at(i), 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, pyramid.view(i),
                                      pyramid.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            rhi.writeDescriptorBuffer({sets.at(i), 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, results[i].buffer, bytes});
        }
    }

    void record(rhi::ICommandRecorder& recorder, unsigned slot, const BloomLayout& sizes) const {
        recorder.bindComputePipeline(pipeline);
        recorder.bindComputeDescriptorSet(layout, sets.at(slot));
        recorder.dispatch((sizes.base.width + 7) / 8, (sizes.base.height + 7) / 8, sizes.levels);
        const auto& buffer = results.at(slot);
        recorder.bufferBarrier({buffer.buffer, 0, buffer.size, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
    }

    rhi::IRhi& rhi;
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    std::vector<VkDescriptorSet> sets;
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    std::array<rhi::GpuBuffer, 2> results{};
};

void check(test::VulkanComputeFixture& host, VkExtent2D size, const std::vector<char>& downsample,
           const std::vector<char>& inspection, bool wide = false) {
    auto& backend = *host.backend;
    const std::array inputs{signal(size, 0), signal(size, 1)};
    std::array<std::unique_ptr<test::ComputeTexture>, 2> sources;
    for (unsigned i = 0; i < 2; ++i)
        sources[i] = std::make_unique<test::ComputeTexture>(
            backend, size.width, size.height, 1, 4, VK_FORMAT_R32G32B32A32_SFLOAT, inputs[i]);
    BloomPyramid pyramid(backend, size, 6, 32ULL * 1024 * 1024, {sources[0]->view, sources[1]->view}, downsample, wide);
    Readback readback(backend);
    readback.prepare(pyramid, inspection);
    const auto shape = pyramid.layout();
    float peak = 0.F;
    std::size_t pixels = 0;
    struct Case {
        float threshold;
        BloomExtraction signal;
        bool peakWeighted;
        BloomReduction reduction = BloomReduction::Spatial;
    };
    std::vector<Case> cases{{.25F, BloomExtraction::FilterDefault, wide}};
    // Toggle the signal on the same pyramid. Keep the previous kernel and
    // verify the result again after restoring the original view profile.
    if (size.width == 65) {
        cases.push_back({1.5F, wide ? BloomExtraction::PerChannel : BloomExtraction::Peak, !wide});
        cases.push_back({1.5F, BloomExtraction::PerChannel, false, BloomReduction::Karis});
    }
    cases.push_back({1.5F, BloomExtraction::FilterDefault, wide});
    for (const auto& probe : cases) {
        host.submit([&](rhi::ICommandRecorder& recorder, VkCommandBuffer) {
            for (unsigned slot = 0; slot < 2; ++slot) {
                RenderGraph graph;
                rhi::ImageBarrierDesc hdr;
                hdr.image = sources[slot]->image.image;
                hdr.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                hdr.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                hdr.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
                const auto source = graph.importImage("source", hdr, sources[slot]->view);
                const auto chain = pyramid.schedule(graph, slot, source, probe.threshold, 0.F,
                                                    probe.signal, probe.reduction);
                const auto pass = graph.addCommandPass("readback", [&](rhi::ICommandRecorder& cmd) {
                    readback.record(cmd, slot, shape);
                });
                for (unsigned i = 0; i < chain.count; ++i)
                    graph.use(pass, chain.images.at(i), RenderGraphUsage::ComputeSampled, false);
                graph.markSideEffect(pass);
                std::string error;
                if (!graph.compile(error)) throw std::runtime_error(error);
                graph.execute(&recorder);
            }
        });
        for (unsigned slot = 0; slot < 2; ++slot) {
            const bool karis = probe.reduction == BloomReduction::Karis;
            const auto expected = reference(inputs[slot], shape, probe.threshold, wide, probe.peakWeighted, karis);
            auto& buffer = readback.results[slot];
            require(expected.size() * sizeof(Pixel) == buffer.size, "Missing level or invalid readback size");
            host.allocator.invalidate(buffer, 0, buffer.size);
            const auto baseCount = shape.base.width * shape.base.height;
            float pulse = 0.F;
            for (std::size_t i = 0; i < expected.size(); ++i) {
                Pixel actual{};
                std::memcpy(&actual, static_cast<const char*>(buffer.mapped) + i * sizeof(Pixel), sizeof(Pixel));
                if (i >= baseCount) pulse = std::max(pulse, actual[1]);
                for (unsigned c = 0; c < 4; ++c) {
                    const float target = expected[i][c];
                    const float error = std::abs(actual[c] - target);
                    // The peak-weighted mean is rounded once per half-float level.
                    const bool exact = (c == 3 && !karis) ||
                        (!probe.peakWeighted && (i < baseCount || (c == 0 && !karis)));
                    require(std::isfinite(actual[c]) && error <= (exact ? 0.F : .005F * std::max(1.F, target)),
                            "Unexpected bloom reduction or clipped edge");
                    peak = std::max(peak, error);
                }
            }
            if (karis) {
                const auto spatial = reference(inputs[slot], shape, probe.threshold, wide, false, false);
                float control = 0.F;
                for (std::size_t i = baseCount; i < spatial.size(); ++i) control = std::max(control, spatial[i][1]);
                require(pulse > 0.F && pulse < control, "Range filter did not suppress an isolated impulse");
                std::cout << "peak-weighted taps: wide=" << wide << " slot=" << slot
                          << " pulse=" << pulse << " spatial=" << control << '\n';
            }
            pixels += expected.size();
        }
    }
    std::cout << size.width << 'x' << size.height << " levels=" << shape.levels << " pixels=" << pixels
              << " maximumError=" << peak << " bytes=" << pyramid.allocatedBytes() << '\n';
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 3, "Expected bloom compute and readback shaders");
    test::VulkanComputeFixture host(true, false, false, false, false, false, true);
    const auto downsample = readBinaryFile(argv[1]);
    const auto inspection = readBinaryFile(argv[2]);
    for (auto extent : {VkExtent2D{1, 1}, VkExtent2D{1, 17}, VkExtent2D{17, 9},
                        VkExtent2D{65, 65}, VkExtent2D{883, 497}, VkExtent2D{1280, 720}}) {
        check(host, extent, downsample, inspection);
        if (extent.width == 65) check(host, extent, downsample, inspection, true);
        require(!host.errors && !host.allocator.statistics().liveBuffers && !host.allocator.statistics().liveImages,
                "Bloom validation or resource retirement failure");
    }
    std::cout << "PASS: two slots, two thresholds, independent extraction and blur, every mip, validation=0 resources=0\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

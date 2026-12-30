#include "../support/VulkanComputeFixture.hpp"
#include "resources/BinaryFile.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace azurerender;
namespace {
constexpr unsigned axis = 33, samples = axis * axis * axis;
constexpr std::array<float, 4> chroma{1.42F, .95F, 1.2F, 0.F};
using Color = std::array<double, 3>;

struct Probe {
    test::VulkanComputeFixture host;
    rhi::VulkanRhi& gpu = *host.backend;
    rhi::GpuBuffer output{};
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool pool{};
    VkPipelineLayout layout{};
    VkShaderModule module{};
    VkPipeline pipeline{};

    ~Probe() {
        if (pipeline) gpu.destroyPipeline(pipeline);
        if (module) gpu.destroyShaderModule(module);
        if (layout) gpu.destroyPipelineLayout(layout);
        if (pool) gpu.destroyDescriptorPool(pool);
        if (setLayout) gpu.destroyDescriptorSetLayout(setLayout);
        if (output.buffer) host.allocator.destroyBuffer(output);
    }
    const float* evaluate(const char* shader) {
        constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
        output = host.allocator.createBuffer(samples * 20 * sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        setLayout = gpu.createDescriptorSetLayout({{0, storage, 1, compute}});
        pool = gpu.createDescriptorPool({{{storage, 1}}, 1});
        const auto set = gpu.allocateDescriptorSets(pool, setLayout, 1).at(0);
        gpu.writeDescriptorBuffer({set, 0, storage, output.buffer, output.size});
        const rhi::PushConstantRangeDesc range{compute, sizeof(chroma)};
        layout = gpu.createPipelineLayout(setLayout, &range);
        module = gpu.createShaderModule(readBinaryFile(shader));
        pipeline = gpu.createComputePipeline({module, layout});
        host.submit([&](rhi::ICommandRecorder& commands, VkCommandBuffer) {
            commands.bindComputePipeline(pipeline);
            commands.bindComputeDescriptorSet(layout, set);
            commands.pushConstants(layout, compute, 0, chroma.data(), sizeof(chroma));
            commands.dispatch((samples + 63) / 64, 1, 1);
            commands.bufferBarrier({output.buffer, 0, output.size, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
        });
        host.allocator.invalidate(output, 0, output.size);
        return static_cast<const float*>(output.mapped);
    }
};

void verify(const float* result) {
    constexpr Color tint{1.1, .8, .95}, gain{.95, 1.08, .93}, gamma{.9, 1.1, 1.2}, lift{.05, -.015, .1};
    std::array<double, 4> errors{}, sums{};
    double peak = 0, complete = 0;
    unsigned greys = 0, belowBlack = 0, aboveWhite = 0;
    for (unsigned i = 0; i < samples; ++i) {
        const Color rgb{double(i % axis) / 32, double(i / axis % axis) / 32, double(i / (axis * axis)) / 32};
        const auto bounds = std::minmax_element(rgb.begin(), rgb.end());
        const auto spread = *bounds.second - *bounds.first;
        const double y = .299 * rgb[0] + .587 * rgb[1] + .114 * rgb[2];
        const auto* values = result + 20 * i;
        for (unsigned j = 0; j < 20; ++j)
            if (!std::isfinite(values[j])) throw std::runtime_error("Non-finite scene grade");
        if (!spread) ++greys;
        const double radius = std::pow(rgb[0] - .5, 2) + std::pow(rgb[1] - .5, 2);
        const double mask = .2 + .8 * std::clamp((.390625 - radius) / .375, 0., 1.);
        complete = std::max(complete, std::abs(mask - values[19]));
        for (unsigned c = 0; c < 3; ++c) {
            const auto slope = (rgb[c] - y) * (1. - spread);
            for (unsigned k = 0; k < chroma.size(); ++k) {
                const auto actual = double(values[4 * k + c]);
                const auto error = std::abs(actual - rgb[c] * (1. + slope * chroma[k]));
                if (!spread && actual != rgb[c]) throw std::runtime_error("Neutral axis changed");
                errors[k] = std::max(errors[k], error);
                sums[k] += error;
                peak = std::max(peak, actual);
            }
            const auto tinted = rgb[c] * (1. + slope * 1.42) * tint[c];
            const auto energy = (tinted * 1.125 - .0625) * std::sqrt(2.) * mask;
            const auto graded = values[16 + c];
            if (energy < 0.) {
                ++belowBlack;
                const double black = std::pow(std::max(0., lift[c]), 1. / gamma[c]);
                if (std::abs(graded - black) > .00002)
                    throw std::runtime_error("Negative radiance cancelled lift");
            }
            if (graded > 1.F) ++aboveWhite;
            const auto scaled = std::max(0., energy) * gain[c];
            const auto lgg = std::pow(std::max(0., scaled + (1. - scaled) * lift[c]), 1. / gamma[c]);
            complete = std::max(complete, std::abs(lgg - graded));
        }
    }
    std::cout << "samples=" << samples << " neutral=" << greys << " peak=" << peak << " ordering=" << complete << '\n';
    std::cout << "channels below black=" << belowBlack << " above white=" << aboveWhite << '\n';
    for (unsigned k = 0; k < chroma.size(); ++k) {
        std::cout << "amount=" << chroma[k] << " max=" << errors[k] << " mean=" << sums[k] / (3 * samples) << '\n';
        if (errors[k] > 1.e-6) throw std::runtime_error("Unexpected relative chroma");
    }
    if (!belowBlack || !aboveWhite || greys != axis || peak <= 1.3 || complete > .00002)
        throw std::runtime_error("Unexpected scene grade order or dynamic range");
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("Expected the scene grade compute probe");
    Probe probe;
    verify(probe.evaluate(argv[1]));
    if (probe.host.errors.load()) throw std::runtime_error("Vulkan validation errors");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

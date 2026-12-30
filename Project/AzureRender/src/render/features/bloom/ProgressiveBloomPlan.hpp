#pragma once

#include "render/features/bloom/BloomConfiguration.hpp"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include <vulkan/vulkan.h>

namespace azurerender {

// One producer per image. Step indices are also the resource indices used
// when wiring the compute passes. The last image is the display input.
struct ProgressiveBloomPlan {
    enum class Operation : std::uint32_t { Extract, Reduce, Horizontal, Vertical, Combine };
    static constexpr unsigned scene = ~0U;
    struct Step {
        Operation operation;
        VkExtent2D extent;
        unsigned source, detail;
    };
    VkExtent2D source{};
    std::vector<Step> steps;
    unsigned levels = 0;
    VkDeviceSize bytes = 0;

    static ProgressiveBloomPlan build(VkExtent2D extent, unsigned requested, unsigned slots,
                                      BloomReconstruction mode, unsigned resolution) {
        if (!extent.width || !extent.height || extent.width > 8192 || extent.height > 8192 ||
            !requested || requested > 6 || !slots || slots > 8 || !resolution || resolution > 10 ||
            (mode != BloomReconstruction::Progressive && mode != BloomReconstruction::ProgressiveWide))
            throw std::invalid_argument("Invalid progressive bloom layout");

        const bool wide = mode == BloomReconstruction::ProgressiveWide;
        const unsigned stride = wide ? 4 : 2;
        const unsigned limit = std::min(requested, wide ? 4U : 6U);
        // Interpolate between a 512 px reference and the physical output.
        // Never supersample a small render target. Keep the source aspect
        // ratio even when the reference width does not divide evenly.
        const unsigned scaled = (512 * (10 - resolution) + extent.width * resolution) / 10;
        const unsigned width = std::min(extent.width, std::max(1U, scaled / 4 * 4));
        const auto levelSize = [&](unsigned w) {
            return VkExtent2D{w, std::max(1U, w * extent.height / extent.width)};
        };
        ProgressiveBloomPlan plan;
        plan.source = extent;
        const auto append = [&](Operation op, VkExtent2D size, unsigned src, unsigned detail = scene) {
            plan.steps.push_back({op, size, src, detail});
            return static_cast<unsigned>(plan.steps.size() - 1);
        };
        unsigned detail[6]{};
        unsigned current = append(Operation::Extract, levelSize(width), scene);
        plan.levels = 1;
        for (unsigned w = width / stride; plan.levels < limit && w; w /= stride) {
            const auto size = levelSize(w);
            current = append(Operation::Reduce, size, current);
            current = append(Operation::Horizontal, size, current);
            current = append(Operation::Vertical, size, current);
            detail[plan.levels++] = current;
        }
        for (unsigned i = plan.levels - 1; i > 0; --i) {
            const auto fine = detail[i - 1];
            current = append(Operation::Combine, plan.steps[fine].extent, current, fine);
        }
        // Output follows the existing padded half-size sampling convention.
        plan.steps.back().extent = {(extent.width + 1) / 2, (extent.height + 1) / 2};
        for (const auto& step : plan.steps)
            plan.bytes += VkDeviceSize(step.extent.width) * step.extent.height * 8 * slots;
        return plan;
    }
};

} // namespace azurerender

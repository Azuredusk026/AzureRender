#include "app/DisplayPipelines.hpp"
#include "app/HudGeometry.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/VulkanRhi.hpp"
#include "support/Check.hpp"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <set>

using namespace azurerender;

namespace {
template<class Handle>
Handle handle(std::uintptr_t number) {
    return reinterpret_cast<Handle>(number);
}

const auto output = handle<VkRenderPass>(41);
const auto linear = handle<VkRenderPass>(42);
const auto descriptors = handle<VkDescriptorSetLayout>(43);
const auto cache = handle<VkPipelineCache>(44);

// Intercept only the Vulkan calls made by the production pipeline builder.
struct Trace {
    unsigned failAt{}, calls{}, pipelines{};
    bool injected{}, invalidRelease{};
    VkRenderPass gradeTarget{};
    VkPipelineLayout postLayout{}, hudLayout{};
    VkShaderModule triangle{}, gradeFragment{};
    std::set<VkShaderModule> shaders;
    std::set<VkPipeline> active;
    std::set<VkPipelineLayout> layouts;

    template<class T>
    VkResult create(T* out, std::set<T>& live) {
        if (++calls == failAt) {
            injected = true;
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        *out = handle<T>(calls);
        live.insert(*out);
        return VK_SUCCESS;
    }
} trace;
std::vector<char> expectedGrade;

// A failed test assertion must never unwind through the Vulkan C ABI.
template<class Operation>
VkResult intercept(Operation operation) noexcept {
    try {
        return operation();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return VK_ERROR_INITIALIZATION_FAILED;
    }
}
} // namespace

extern "C" VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(
    VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
    properties->bufferFeatures = VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT;
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateShaderModule(
    VkDevice, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks*, VkShaderModule* out) {
    return intercept([&] {
        const auto result = trace.create(out, trace.shaders);
        if (result == VK_SUCCESS && info->codeSize == expectedGrade.size() &&
            std::memcmp(info->pCode, expectedGrade.data(), expectedGrade.size()) == 0)
            trace.gradeFragment = *out;
        return result;
    });
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroyShaderModule(VkDevice, VkShaderModule shader,
                                                            const VkAllocationCallbacks*) {
    if (!trace.shaders.erase(shader)) trace.invalidRelease = true;
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineLayout(
    VkDevice, const VkPipelineLayoutCreateInfo* info, const VkAllocationCallbacks*, VkPipelineLayout* out) {
    return intercept([&] {
        const auto result = trace.create(out, trace.layouts);
        if (result != VK_SUCCESS) return result;
        if (info->setLayoutCount) {
            AZURE_TEST_CHECK(info->setLayoutCount == 1 && info->pSetLayouts[0] == descriptors);
            AZURE_TEST_CHECK(info->pushConstantRangeCount == 1);
            const auto& push = info->pPushConstantRanges[0];
            AZURE_TEST_CHECK(push.stageFlags == VK_SHADER_STAGE_FRAGMENT_BIT && push.offset == 0 && push.size == 128);
            trace.postLayout = *out;
        } else {
            AZURE_TEST_CHECK(!info->pushConstantRangeCount);
            trace.hudLayout = *out;
        }
        return result;
    });
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroyPipelineLayout(VkDevice, VkPipelineLayout layout,
                                                              const VkAllocationCallbacks*) {
    if (!trace.active.empty() || !trace.layouts.erase(layout)) trace.invalidRelease = true;
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(
    VkDevice, VkPipelineCache usedCache, uint32_t count, const VkGraphicsPipelineCreateInfo* info,
    const VkAllocationCallbacks*, VkPipeline* out) {
    return intercept([&] {
        AZURE_TEST_CHECK(usedCache == cache && count == 1 && info->stageCount == 2);
        AZURE_TEST_CHECK(trace.shaders.count(info->pStages[0].module) && trace.shaders.count(info->pStages[1].module));
        const bool grade = info->pStages[1].module == trace.gradeFragment;
        const bool hud = info->layout == trace.hudLayout;
        AZURE_TEST_CHECK(info->layout == (hud ? trace.hudLayout : trace.postLayout));
        AZURE_TEST_CHECK(info->renderPass == (grade ? trace.gradeTarget : output));
        AZURE_TEST_CHECK(!info->pDepthStencilState->depthTestEnable && !info->pDepthStencilState->depthWriteEnable);
        AZURE_TEST_CHECK(info->pRasterizationState->cullMode == VK_CULL_MODE_NONE);
        AZURE_TEST_CHECK(info->pColorBlendState->attachmentCount == 1);
        const auto& blend = info->pColorBlendState->pAttachments[0];
        AZURE_TEST_CHECK(bool(blend.blendEnable) == !grade);
        if (!grade) {
            AZURE_TEST_CHECK(blend.srcColorBlendFactor == VK_BLEND_FACTOR_SRC_ALPHA);
            AZURE_TEST_CHECK(blend.dstColorBlendFactor == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
            AZURE_TEST_CHECK(blend.srcAlphaBlendFactor == VK_BLEND_FACTOR_ONE);
            AZURE_TEST_CHECK(blend.dstAlphaBlendFactor == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
        }
        const auto& vertex = *info->pVertexInputState;
        if (hud) {
            AZURE_TEST_CHECK(vertex.vertexBindingDescriptionCount == 1 && vertex.vertexAttributeDescriptionCount == 2);
            AZURE_TEST_CHECK(vertex.pVertexBindingDescriptions[0].stride == sizeof(HudVertex));
            const auto* attr = vertex.pVertexAttributeDescriptions;
            AZURE_TEST_CHECK(attr[0].format == VK_FORMAT_R32G32_SFLOAT && attr[0].offset == offsetof(HudVertex, position));
            AZURE_TEST_CHECK(attr[1].format == VK_FORMAT_R8G8B8A8_UNORM && attr[1].offset == offsetof(HudVertex, color));
        } else {
            AZURE_TEST_CHECK(!vertex.vertexBindingDescriptionCount && !vertex.vertexAttributeDescriptionCount);
            if (!trace.triangle) trace.triangle = info->pStages[0].module;
            AZURE_TEST_CHECK(trace.triangle == info->pStages[0].module);
        }
        ++trace.pipelines;
        return trace.create(out, trace.active);
    });
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroyPipeline(VkDevice, VkPipeline pipeline, const VkAllocationCallbacks*) {
    if (!trace.active.erase(pipeline)) trace.invalidRelease = true;
}

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    const auto directory = std::filesystem::u8path(argv[1]);
    rhi::GpuAllocator allocator;
    rhi::VulkanRhiOptions options;
    options.pipelineCache = cache;
    rhi::VulkanRhi backend({}, {}, {}, {}, allocator, options);
    for (bool showcase : {false, true}) {
        expectedGrade = readBinaryFile((directory / (showcase ? "inner_outline_showcase.frag.spv"
                                                             : "inner_outline.frag.spv")).u8string());
        // Two layouts, five modules and three pipelines. Fail each allocation independently.
        for (unsigned fail = 0; fail <= 10; ++fail) {
            trace = {};
            trace.failAt = fail;
            trace.gradeTarget = showcase ? output : linear;
            try {
                DisplayPipelines display(backend, directory, {descriptors, trace.gradeTarget, output, showcase});
                AZURE_TEST_CHECK(!fail && trace.calls == 10 && trace.pipelines == 3);
                AZURE_TEST_CHECK(trace.shaders.empty() && trace.active.size() == 3 && trace.layouts.size() == 2);
                AZURE_TEST_CHECK(trace.gradeFragment && display.postLayout() == trace.postLayout);
                AZURE_TEST_CHECK(trace.active.count(display.grade()) && trace.active.count(display.hud()));
                AZURE_TEST_CHECK(trace.active.count(display.noise()));
            } catch (const std::runtime_error&) {
                if (!trace.injected) throw;
            }
            AZURE_TEST_CHECK(!trace.invalidRelease && trace.injected == bool(fail));
            AZURE_TEST_CHECK(trace.shaders.empty() && trace.active.empty() && trace.layouts.empty());
        }
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

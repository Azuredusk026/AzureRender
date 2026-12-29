#include "render/features/screen_effects/DisplayPipelines.hpp"
#include "app/HudGeometry.hpp"
#include "render/ColorGradingLut.hpp"
#include "render/RenderSettings.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/VulkanRhi.hpp"
#include "support/Check.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <set>

using namespace azurerender;

namespace {
template <class Handle> Handle handle(std::uintptr_t number) { return reinterpret_cast<Handle>(number); }

const auto output = handle<VkRenderPass>(41);
const auto linear = handle<VkRenderPass>(42);
const auto descriptors = handle<VkDescriptorSetLayout>(43);
const auto cache = handle<VkPipelineCache>(44);
const auto commands = handle<VkCommandBuffer>(45);
const auto scene = handle<VkDescriptorSet>(46);
const auto vertices = handle<VkBuffer>(47);
const auto displayImage = handle<VkImage>(48);
const auto historyImage = handle<VkImage>(49);

struct Trace {
    unsigned failAt{}, calls{}, pipelines{};
    bool injected{}, invalidRelease{}, bloomPyramid{};
    VkRenderPass gradeTarget{};
    VkPipelineLayout postLayout{}, hudLayout{};
    VkShaderModule triangle{}, gradeFragment{};
    VkPipeline grade{}, noise{}, hud{};
    std::set<VkShaderModule> shaders;
    std::set<VkPipeline> active;
    std::set<VkPipelineLayout> layouts;

    template <class T> VkResult create(T* out, std::set<T>& live) {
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

struct DrawTrace {
    unsigned step = 0;
    bool valid = true;
    std::array<float, 32> grade{};
    std::array<float, 4> noise{};

    void expect(VkCommandBuffer buffer, unsigned expected, bool ok) noexcept {
        valid &= buffer == commands && step == expected && ok;
        ++step;
    }
    std::uint32_t word(unsigned index) const {
        std::uint32_t bits;
        std::memcpy(&bits, &grade.at(index), sizeof(bits));
        return bits;
    }
} draw;

// A failed test assertion must never unwind through the Vulkan C ABI.
template <class Operation> VkResult intercept(Operation operation) noexcept {
    try {
        return operation();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return VK_ERROR_INITIALIZATION_FAILED;
    }
}
} // namespace

extern "C" VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice, VkFormat,
                                                                          VkFormatProperties* properties) {
    *properties = {};
    properties->bufferFeatures = VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT;
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateShaderModule(VkDevice, const VkShaderModuleCreateInfo* info,
                                                               const VkAllocationCallbacks*, VkShaderModule* out) {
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

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineLayout(VkDevice, const VkPipelineLayoutCreateInfo* info,
                                                                 const VkAllocationCallbacks*,
                                                                 VkPipelineLayout* out) {
    return intercept([&] {
        const auto result = trace.create(out, trace.layouts);
        if (result != VK_SUCCESS) return result;
        if (info->setLayoutCount) {
            AZURE_TEST_CHECK(info->setLayoutCount == 1 && info->pSetLayouts[0] == descriptors);
            AZURE_TEST_CHECK(info->pushConstantRangeCount == 1);
            const auto& push = info->pPushConstantRanges[0];
            AZURE_TEST_CHECK(push.stageFlags == VK_SHADER_STAGE_FRAGMENT_BIT && push.offset == 0 &&
                             push.size == 128);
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

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(VkDevice, VkPipelineCache usedCache,
                                                                    uint32_t count,
                                                                    const VkGraphicsPipelineCreateInfo* info,
                                                                    const VkAllocationCallbacks*,
                                                                    VkPipeline* out) {
    return intercept([&] {
        AZURE_TEST_CHECK(usedCache == cache && count == 1 && info->stageCount == 2);
        AZURE_TEST_CHECK(trace.shaders.count(info->pStages[0].module) &&
                         trace.shaders.count(info->pStages[1].module));
        const bool grade = info->pStages[1].module == trace.gradeFragment;
        const bool hud = info->layout == trace.hudLayout;
        AZURE_TEST_CHECK(!info->pStages[0].pSpecializationInfo);
        const auto* spec = info->pStages[1].pSpecializationInfo;
        if (grade && trace.bloomPyramid) {
            AZURE_TEST_CHECK(spec && spec->mapEntryCount == 1 && spec->pMapEntries && spec->pData);
            const auto& entry = spec->pMapEntries[0];
            AZURE_TEST_CHECK(entry.constantID == 0 && entry.offset == 0 && entry.size == sizeof(VkBool32));
            AZURE_TEST_CHECK(spec->dataSize == sizeof(VkBool32));
            VkBool32 enabled{};
            std::memcpy(&enabled, spec->pData, sizeof(enabled));
            AZURE_TEST_CHECK(enabled == VK_TRUE);
        } else {
            AZURE_TEST_CHECK(!spec);
        }
        AZURE_TEST_CHECK(info->layout == (hud ? trace.hudLayout : trace.postLayout));
        AZURE_TEST_CHECK(info->renderPass == (grade ? trace.gradeTarget : output));
        AZURE_TEST_CHECK(!info->pDepthStencilState->depthTestEnable &&
                         !info->pDepthStencilState->depthWriteEnable);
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
            AZURE_TEST_CHECK(vertex.vertexBindingDescriptionCount == 1 &&
                             vertex.vertexAttributeDescriptionCount == 2);
            AZURE_TEST_CHECK(vertex.pVertexBindingDescriptions[0].stride == sizeof(HudVertex));
            const auto* attr = vertex.pVertexAttributeDescriptions;
            AZURE_TEST_CHECK(attr[0].format == VK_FORMAT_R32G32_SFLOAT &&
                             attr[0].offset == offsetof(HudVertex, position));
            AZURE_TEST_CHECK(attr[1].format == VK_FORMAT_R8G8B8A8_UNORM &&
                             attr[1].offset == offsetof(HudVertex, color));
        } else {
            AZURE_TEST_CHECK(!vertex.vertexBindingDescriptionCount && !vertex.vertexAttributeDescriptionCount);
            if (!trace.triangle) trace.triangle = info->pStages[0].module;
            AZURE_TEST_CHECK(trace.triangle == info->pStages[0].module);
        }
        ++trace.pipelines;
        const auto result = trace.create(out, trace.active);
        if (result == VK_SUCCESS) (grade ? trace.grade : hud ? trace.hud : trace.noise) = *out;
        return result;
    });
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroyPipeline(VkDevice, VkPipeline pipeline,
                                                        const VkAllocationCallbacks*) {
    if (!trace.active.erase(pipeline)) trace.invalidRelease = true;
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdBindPipeline(VkCommandBuffer buffer, VkPipelineBindPoint point,
                                                        VkPipeline pipeline) {
    draw.expect(buffer,
                pipeline == trace.grade   ? 0
                : pipeline == trace.noise ? 4
                                          : 7,
                point == VK_PIPELINE_BIND_POINT_GRAPHICS && trace.active.count(pipeline));
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdBindDescriptorSets(VkCommandBuffer buffer, VkPipelineBindPoint point,
                                                              VkPipelineLayout layout, uint32_t first,
                                                              uint32_t count, const VkDescriptorSet* sets,
                                                              uint32_t offsets, const uint32_t*) {
    draw.expect(buffer, 1,
                point == VK_PIPELINE_BIND_POINT_GRAPHICS && layout == trace.postLayout && first == 0 &&
                    count == 1 && sets && sets[0] == scene && offsets == 0);
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdPushConstants(VkCommandBuffer buffer, VkPipelineLayout layout,
                                                         VkShaderStageFlags stages, uint32_t offset, uint32_t size,
                                                         const void* data) {
    const bool grade = size == sizeof(draw.grade);
    draw.expect(buffer, grade ? 2 : 5,
                data && (grade || size == sizeof(draw.noise)) && layout == trace.postLayout &&
                    stages == VK_SHADER_STAGE_FRAGMENT_BIT && offset == 0);
    if (draw.valid) std::memcpy(grade ? draw.grade.data() : draw.noise.data(), data, size);
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers(VkCommandBuffer buffer, uint32_t first,
                                                             uint32_t count, const VkBuffer* buffers,
                                                             const VkDeviceSize* offsets) {
    draw.expect(buffer, 8,
                !first && count == 1 && buffers && buffers[0] == vertices && offsets && offsets[0] == 512);
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdDraw(VkCommandBuffer buffer, uint32_t count, uint32_t instances,
                                                uint32_t first, uint32_t firstInstance) {
    draw.expect(buffer,
                count == 42      ? 9
                : draw.step == 3 ? 3
                                 : 6,
                (count == 3 || count == 42) && instances == 1 && !first && !firstInstance);
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkCmdCopyImage(VkCommandBuffer buffer, VkImage source,
                                                     VkImageLayout sourceLayout, VkImage destination,
                                                     VkImageLayout destinationLayout, uint32_t count,
                                                     const VkImageCopy* regions) {
    const auto color = [](const VkImageSubresourceLayers& layers) {
        return layers.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT && !layers.mipLevel && !layers.baseArrayLayer &&
               layers.layerCount == 1;
    };
    draw.expect(buffer, 10,
                source == displayImage && destination == historyImage &&
                    sourceLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
                    destinationLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && count == 1 && regions &&
                    color(regions->srcSubresource) && color(regions->dstSubresource) &&
                    regions->extent.width == 1280 && regions->extent.height == 720 && regions->extent.depth == 1);
}

static void verifyDrawing(const DisplayPipelines& display) {
    rhi::VulkanCommandRecorder recorder(commands, false);
    RenderSettings settings;
    settings.innerOutlineEnabled = false;
    settings.grade.lift = {-.49999F, 0.F, .5F};
    settings.grade.gamma = {1.9999F, 1.00048828125F, .5F};
    settings.grade.lensDispersion = {.031249F, -.031249F};
    settings.grade.sourceJitterPixels = {-.25F, .5F};
    settings.grade.lut.asset = "film";
    DisplayPipelines::Grade options{32, ColorGradingInputDomain::LogC3FullLog, 3.F, true};
    const std::array<float, 4> noise{.8F, 1.25F, 1280.F, 720.F};
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    display.recordNoise(recorder, .8F, 1.25F, {1280, 720});
    display.recordHud(recorder, vertices, 512, 42);
    recorder.copyColorImage(displayImage, historyImage, {1280, 720});
    AZURE_TEST_CHECK(draw.valid && draw.step == 11 && draw.noise == noise);
    AZURE_TEST_CHECK(draw.grade[0] == 0 && draw.word(5) == 1 && draw.grade[6] == settings.bloom.strength);
    AZURE_TEST_CHECK(draw.word(7) == 0x3800B400U && draw.word(23) == 0xA8002800U);
    AZURE_TEST_CHECK(draw.grade[15] == 3 && draw.grade[24] == 32 && draw.grade[26] == 1 && draw.grade[27] == 1);
    AZURE_TEST_CHECK(draw.word(28) == 0x4000B800U && draw.word(29) == 0x3C000000U && draw.word(30) == 0x38003800U);
    AZURE_TEST_CHECK(draw.grade[31] == settings.grade.vignetteOuter);

    settings.diagnosticView = 2;
    settings.grade.lut.asset.clear();
    settings.grade.toneMappingEnabled = false;
    options.bloom = DisplayPipelines::Bloom::Isolated;
    options.encodeSrgb = false;
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && draw.step == 4 && draw.grade[0] == 0 && draw.word(5) == 2);
    settings.innerOutlineEnabled = true;
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && draw.step == 4 && draw.grade[0] == 1 && draw.word(5) == 2);
    AZURE_TEST_CHECK(draw.grade[24] == 0 && draw.grade[27] == 0);
    const auto reject = [&] {
        draw = {};
        try {
            display.recordGrade(recorder, scene, settings, options);
        } catch (const std::invalid_argument&) {
            return draw.step == 0;
        }
        return false;
    };
    options.bloomSpread = 256;
    AZURE_TEST_CHECK(reject());
    options.bloomSpread = 153;
    options.bloomLevels = 7;
    AZURE_TEST_CHECK(reject());
    options.bloomLevels = 6;
    if (trace.bloomPyramid) {
        draw = {};
        display.recordGrade(recorder, scene, settings, options);
        AZURE_TEST_CHECK(draw.valid && draw.step == 4 && draw.word(5) == (2U | (6U << 2U) | (153U << 8U)));
        options.wideBloom = true;
        settings.bloom.scatter = .357F;
        draw = {};
        display.recordGrade(recorder, scene, settings, options);
        AZURE_TEST_CHECK(draw.valid && draw.word(5) == (2U | (6U << 2U) | 64U | (208U << 8U)));
        settings.bloom.scatter.reset();
        options.wideBloom = false;
    } else {
        AZURE_TEST_CHECK(reject());
        options.bloomLevels = 0;
    }
    options.bloom = DisplayPipelines::Bloom::Disabled;
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && draw.step == 4 && !draw.word(5) && draw.grade[6] == 0);
    settings.grade.whiteBalance = {-40.F, 17.F};
    settings.grade.toneCurve = ToneCurve::Neutral;
    settings.grade.toneMappingEnabled = true;
    settings.grade.lutContribution = .25F;
    settings.bloom.scatter = .5F;
    settings.bloom.softKnee = .25F;
    settings.antiAliasing = 3;
    options.bloomLevels = 0;
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && draw.step == 4 && draw.word(5) == 0x11D88061U);
    AZURE_TEST_CHECK(static_cast<unsigned>(draw.grade[20]) == 0xBF4003U);
    settings.grade.whiteBalance = {};
    settings.grade.vibrance = 1.42F;
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && draw.word(5) == 0x56998061U);
    settings.grade.vibrance = -2.F;
    settings.grade.whiteBalance = {-100.F, 100.F};
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && draw.word(5) == 0xE0658061U);
    // Stage two must not repeat the display curve, lookup or coverage.
    settings.diagnosticView = 0;
    settings.grade.lut.asset = "film";
    options.sceneGraded = true;
    settings.grade.exposureEv = 1.25F;
    settings.grade.vignetteStrength = 1.F;
    draw = {};
    display.recordGrade(recorder, scene, settings, options);
    AZURE_TEST_CHECK(draw.valid && (draw.word(5) & 1U) == 0 && draw.grade[4] == 0 && draw.grade[6] == 0);
    AZURE_TEST_CHECK(draw.word(7) == 0 && draw.grade[11] == 0 && draw.word(23) == 0);
    AZURE_TEST_CHECK(draw.grade[15] == 0 && draw.grade[24] == 0 && draw.word(28) == 0x3C000000U);
}

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    const auto directory = std::filesystem::u8path(argv[1]);
    rhi::GpuAllocator allocator;
    rhi::VulkanRhiOptions options;
    options.pipelineCache = cache;
    rhi::VulkanRhi backend({}, {}, {}, {}, allocator, options);
    for (bool showcase : {false, true}) for (bool bloomPyramid : {false, true}) {
        expectedGrade = readBinaryFile(
            (directory / (showcase ? "inner_outline_showcase.frag.spv" : "inner_outline.frag.spv")).u8string());
        // Two layouts, five modules and three pipelines. Fail each allocation independently.
        for (unsigned fail = 0; fail <= 10; ++fail) {
            trace = {};
            trace.failAt = fail;
            trace.bloomPyramid = bloomPyramid;
            trace.gradeTarget = showcase ? output : linear;
            try {
                DisplayPipelines::Targets targets{descriptors, trace.gradeTarget, output, showcase};
                AZURE_TEST_CHECK(!targets.bloomPyramid);
                targets.bloomPyramid = bloomPyramid;
                DisplayPipelines display(backend, directory, targets);
                AZURE_TEST_CHECK(!fail && trace.calls == 10 && trace.pipelines == 3);
                AZURE_TEST_CHECK(trace.shaders.empty() && trace.active.size() == 3 && trace.layouts.size() == 2);
                AZURE_TEST_CHECK(trace.gradeFragment && trace.postLayout && trace.hud && trace.grade &&
                                 trace.noise);
                verifyDrawing(display);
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

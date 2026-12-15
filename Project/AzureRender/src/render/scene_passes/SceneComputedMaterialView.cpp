#include "render/scene_passes/SceneComputedMaterialView.hpp"

#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/MaterialUvGradients.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/Rhi.hpp"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string_view>

namespace azurerender {
namespace {
constexpr ComputedMaterialViewInputs lightingView{1, 0, 0, 1, 2};

bool matchesPolicy(const SceneMaterialViewPolicies& policies, const rhi::GraphicsPipelineDesc& desc,
                   std::string_view name) {
    unsigned fixedClass = UINT32_MAX;
    bool ordinary = false;
    for (const auto& value : desc.fragmentSpecialization) {
        if (value.id == 0) ordinary = value.value == VK_TRUE;
        if (value.id == 1) fixedClass = value.value;
    }
    const unsigned mask = ordinary ? policies.ordinary :
        fixedClass < policies.classes.size() ? policies.classes[fixedClass] : 0U;
    if (!mask) return false;

    // The program lookup has already verified the canonical fragment suffix.
    name.remove_suffix(std::string_view(".frag.spv").size());
    const auto endsWith = [&](std::string_view suffix) {
        return name.size() >= suffix.size() && name.substr(name.size() - suffix.size()) == suffix;
    };
    const bool coverage = endsWith("_coverage");
    if (coverage) name.remove_suffix(std::string_view("_coverage").size());
    const unsigned policy = (endsWith("_lighting") ? 1U : 0U) | (coverage ? 2U : 0U);
    const unsigned single = 1U << policy;
    const unsigned facing = desc.cullMode == VK_CULL_MODE_NONE ? single | (single << 4U) : single;
    return (mask & facing) != 0;
}
} // namespace

void SceneMaterialViewPolicies::observe(const AssetMaterial& material) noexcept {
    if (material.alphaMode == AssetAlphaMode::Blend) return;
    const auto policy = (extendedMaterialLighting(material) ? 1U : 0U) |
                        (material.coverageTexture.present ? 2U : 0U);
    const auto bit = static_cast<std::uint8_t>(1U << (policy + 4U * unsigned(material.doubleSided)));
    const auto index = unsigned(material.materialClass);
    if (ordinaryOpaqueMaterial(material)) ordinary |= bit;
    else if (index < classes.size()) classes[index] |= bit;
}

SceneMaterialViewConfig querySceneMaterialView(const SceneMaterialViewInputs& inputs) {
    SceneMaterialViewConfig result;
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
    const char* disabled = std::getenv("AZURE_DISABLE_COMPUTED_MATERIAL_VIEW");
    if (disabled && std::string_view(disabled) == "1") {
        result.fallback = "disabled";
        return result;
    }
    if (!inputs.depthTest) {
        result.fallback = "depth-test-disabled";
        return result;
    }
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_CLIPMAP_PROBE_FIELD_OBJECT_SHADOWS)
    result.profile = ComputedMaterialViewProfile::ClipmapProbeFieldObjectShadows;
    if (!inputs.irradianceClipmap || !inputs.probeField || !inputs.objectShadow) {
        result.fallback = "lighting-profile";
        return result;
    }
#endif
    auto& caps = result.capabilities;
    caps.quadControl = inputs.quadControl;
    caps.bindless = inputs.bindless;
    caps.singleSample = inputs.singleSample;
    caps.referenceUv = inputs.referenceUv;
    caps.referenceCamera = inputs.referenceCamera;
    caps.depthAvailable = true;
    if (inputs.quadControl && inputs.device != VK_NULL_HANDLE) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(inputs.device, &properties);
        caps.vendorId = properties.vendorID;
        const auto subgroup = queryMaterialUvGradientSupport(inputs.device);
        caps.quadControl = (subgroup.stages & VK_SHADER_STAGE_FRAGMENT_BIT) != 0 &&
                           (subgroup.operations & VK_SUBGROUP_FEATURE_QUAD_BIT) != 0;
    }
    result.fallback = computedMaterialViewEligible(caps, lightingView) ? "ready" : "unsupported-capability-or-policy";
#else
    (void)inputs;
    result.fallback = "build-disabled";
#endif
    return result;
}

void SceneComputedMaterialView::initialize(rhi::IRhi& backend, SceneMaterialViewConfig config,
                                           const SceneMaterialViewPolicies& policies, std::size_t frameCount) {
    reset();
    if (config.capabilities.quadControl) eligible_.assign(frameCount, 0);
    backend_ = &backend;
    config_ = std::move(config);
    policies_ = policies;
}

void SceneComputedMaterialView::prepare(VkPipeline original, const rhi::GraphicsPipelineDesc& desc,
                                        const ShaderPaths& paths) {
    if (desc.alphaBlend || !desc.depthTest ||
        (desc.depthCompare != VK_COMPARE_OP_LESS && desc.depthCompare != VK_COMPARE_OP_LESS_OR_EQUAL &&
         desc.depthCompare != VK_COMPARE_OP_EQUAL)) return;
    if (!computedMaterialViewEligible(config_.capabilities, lightingView)) return;
    const auto source = std::find_if(paths.begin(), paths.end(),
        [&](const auto& item) { return item.first == desc.fragmentShader; });
    if (source == paths.end()) return;
    const auto path = computedMaterialViewProgram(source->second, config_.profile);
    if (!path || !matchesPolicy(policies_, desc, source->second)) return;

    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline alias = VK_NULL_HANDLE;
    try {
        if (aliases_.size() >= 512) throw std::runtime_error("Computed material view pipeline budget exceeded");
        module = backend_->createShaderModule(readBinaryFile(*path));
        auto next = desc;
        next.fragmentShader = module;
        alias = backend_->createGraphicsPipeline(next);
        backend_->destroyShaderModule(module);
        module = VK_NULL_HANDLE;
        aliases_.emplace_back(original, alias);
    } catch (const std::exception& error) {
        if (module) backend_->destroyShaderModule(module);
        if (alias) backend_->destroyPipeline(alias);
        releaseAliases();
        config_.capabilities.quadControl = false;
        config_.fallback = error.what();
        RuntimeDiagnostics::instance().print("render", "Computed material view reference fallback: " + config_.fallback);
    }
}

void SceneComputedMaterialView::updateFrame(std::size_t slot, bool depthAvailable,
                                            const ComputedMaterialViewInputs& inputs) {
    if (eligible_.empty()) return;
    auto caps = config_.capabilities;
    caps.depthAvailable = depthAvailable;
    eligible_.at(slot) = computedMaterialViewEligible(caps, inputs);
}

VkPipeline SceneComputedMaterialView::select(VkPipeline original, std::size_t slot) const {
    if (aliases_.empty()) return original;
    requests_.fetch_add(1, std::memory_order_relaxed);
    if (!eligible_.at(slot)) return original;
    const auto found = std::find_if(aliases_.begin(), aliases_.end(),
        [&](const auto& item) { return item.first == original; });
    if (found == aliases_.end()) return original;
    selections_.fetch_add(1, std::memory_order_relaxed);
    return found->second;
}

SceneComputedMaterialView::Diagnostics SceneComputedMaterialView::diagnostics(std::size_t slot) const {
    return {aliases_.size(), !eligible_.empty() && eligible_.at(slot) != 0,
            requests_.load(std::memory_order_relaxed), selections_.load(std::memory_order_relaxed), config_.fallback};
}

void SceneComputedMaterialView::releaseAliases() noexcept {
    for (const auto& item : aliases_) backend_->destroyPipeline(item.second);
    aliases_.clear();
}

void SceneComputedMaterialView::reset() noexcept {
    releaseAliases();
    backend_ = nullptr;
    config_ = {};
    policies_ = {};
    eligible_.clear();
    requests_.store(0, std::memory_order_relaxed);
    selections_.store(0, std::memory_order_relaxed);
}
} // namespace azurerender

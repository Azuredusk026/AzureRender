#include "render/scene_passes/SceneMaterialUv.hpp"

#include "render/MaterialUvGradients.hpp"
#include "render/ReferenceFmaShader.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/Rhi.hpp"
#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace azurerender {
void SceneMaterialUv::initialize(rhi::IRhi& backend, bool referenceCamera) {
    reset();
    backend_ = &backend;
    referenceCamera_ = referenceCamera;
}

void SceneMaterialUv::requireClass(AssetMaterialClass materialClass) {
    const auto index = static_cast<unsigned>(materialClass);
    if (index >= 32) throw std::invalid_argument("Material UV class exceeds the specialization mask");
    classes_ |= 1U << index;
}

std::vector<char> SceneMaterialUv::readVertexProgram(const std::string& path) const {
    if (!referenceCamera_) return readBinaryFile(path);
    const auto name = std::filesystem::u8path(path).filename().u8string();
    const bool geometry = name.size() > 9 && name.compare(name.size() - 9, 9, ".vert.spv") == 0 &&
        (name.rfind("mesh", 0) == 0 || name.rfind("outline", 0) == 0 ||
         name.rfind("character_snapshot_depth", 0) == 0);
    if (!geometry) return readBinaryFile(path);
    auto reference = path;
    reference.insert(reference.size() - 9, "_reference_camera");
    auto prepared = prepareReferenceFmaShader(readBinaryFile(reference));
    if (prepared.fusedResults != 3)
        throw std::invalid_argument("Reference camera vertex program requires three marked fused operations");
    return std::move(prepared.code);
}

VkShaderModule SceneMaterialUv::createShader(const std::string& path) {
    if (!backend_) throw std::logic_error("Material UV registry is not initialized");
    const auto module = backend_->createShaderModule(readVertexProgram(path));
    try {
        paths_.emplace_back(module, path);
    } catch (...) {
        backend_->destroyShaderModule(module);
        throw;
    }
    return module;
}

bool SceneMaterialUv::releaseShader(VkShaderModule module) {
    const auto entry = std::find_if(paths_.begin(), paths_.end(),
        [module](const auto& item) { return item.first == module; });
    if (entry == paths_.end()) return false;
    paths_.erase(entry);
    backend_->destroyShaderModule(module);
    return true;
}

void SceneMaterialUv::prepare(VkPipeline original, const rhi::GraphicsPipelineDesc& desc) {
    if (!needed()) return;
    if (!backend_) throw std::logic_error("Material UV registry is not initialized");
    bool selected = true;
    for (const auto& item : desc.fragmentSpecialization) {
        if (item.id == 0 && item.value) selected = false;
        if (item.id == 1 && (item.value >= 32 || !(classes_ & (1U << item.value)))) selected = false;
    }
    VkShaderModule module = VK_NULL_HANDLE;
    VkPipeline variant = original;
    try {
        if (selected) {
            const auto source = std::find_if(paths_.begin(), paths_.end(),
                [&](const auto& item) { return item.first == desc.fragmentShader; });
            if (source != paths_.end()) {
                if (const auto path = materialUvGradientProgram(source->second)) {
                    if (variants_.size() >= 512) throw std::runtime_error("Material UV pipeline budget exceeded");
                    module = backend_->createShaderModule(readBinaryFile(*path));
                    auto next = desc;
                    next.fragmentShader = module;
                    variant = backend_->createGraphicsPipeline(next);
                    backend_->destroyShaderModule(module);
                    module = VK_NULL_HANDLE;
                }
            }
        }
        variants_.emplace_back(original, variant);
    } catch (...) {
        if (module) backend_->destroyShaderModule(module);
        if (variant != original) backend_->destroyPipeline(variant);
        throw;
    }
}

VkPipeline SceneMaterialUv::mirroredPipeline(VkPipeline original) const {
    const auto entry = std::find_if(variants_.begin(), variants_.end(),
        [original](const auto& item) { return item.first == original; });
    if (entry == variants_.end()) throw std::logic_error("Material UV pipeline is unavailable");
    return entry->second;
}

void SceneMaterialUv::releaseVariants() noexcept {
    for (const auto& item : variants_) {
        if (item.first != item.second) backend_->destroyPipeline(item.second);
    }
    variants_.clear();
    classes_ = 0;
}

void SceneMaterialUv::reset() noexcept {
    releaseVariants();
    for (const auto& item : paths_) backend_->destroyShaderModule(item.first);
    paths_.clear();
    referenceCamera_ = false;
    backend_ = nullptr;
}
} // namespace azurerender

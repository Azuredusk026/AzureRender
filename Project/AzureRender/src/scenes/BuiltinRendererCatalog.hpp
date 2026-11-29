#pragma once

#include "extensions/RenderPipeline.hpp"
#include "render/RenderSettings.hpp"

#include <string>
#include <vector>

namespace azurerender {

struct RenderPipelineSelection;

struct ShaderFeatureDescriptor {
    std::string id;
    std::string rendererId;
    std::vector<std::string> shaderStages;
};

class BuiltinRendererCatalog final {
public:
    [[nodiscard]] static ExecutableRenderFeatureRegistry createFeatureRegistry();
    [[nodiscard]] static std::vector<RenderPipelineSelection> pipelineDefaults();
    [[nodiscard]] static SceneRendererRegistry createRegistry();
    [[nodiscard]] static std::unique_ptr<ISceneRenderer> createPipeline(const RenderPipelineSelection& selection);
    [[nodiscard]] static std::unique_ptr<ISceneRenderer> createDocumentPipeline(const RenderSettings&, const std::string& fallbackId);
    [[nodiscard]] static std::string documentRendererId(const RenderSettings&, bool hasResources);
    // Data-driven documents use the empty-scene backend until they own meshes.
    [[nodiscard]] static std::string documentRendererId(SceneType requested, bool hasResources);
    [[nodiscard]] static const std::vector<ShaderFeatureDescriptor>&
    shaderFeatures();
};

}  // namespace azurerender

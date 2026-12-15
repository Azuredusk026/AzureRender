#include "render/scene_passes/SceneComputedMaterialView.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace azurerender;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int calls(const rhi::NullRhi& backend, const char* name) {
    return static_cast<int>(std::count_if(backend.calls.begin(), backend.calls.end(),
        [name](const auto& call) { return call.name == name; }));
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected fixture directory");
    const auto directory = std::filesystem::u8path(argv[1]);
    std::filesystem::create_directories(directory);
    const auto program = (directory / "mesh_object_bindless_clipmap_field.frag.spv").u8string();
    const auto aliasPath = computedMaterialViewProgram(program).value();
    std::ofstream(std::filesystem::u8path(aliasPath), std::ios::binary).write("test", 4);

    rhi::NullRhi backend;
    rhi::GraphicsPipelineDesc desc;
    desc.fragmentSpecialization = {{0, VK_TRUE}};
    const auto original = backend.createGraphicsPipeline(desc);
    const SceneComputedMaterialView::ShaderPaths paths{{desc.fragmentShader, program}};
    SceneMaterialViewPolicies policies;
    AssetMaterial material;
    material.alphaMode = AssetAlphaMode::Blend;
    policies.observe(material);
    require(!policies.ordinary, "Blend must retain its original pipeline");
    material.alphaMode = AssetAlphaMode::Opaque;
    material.materialClass = AssetMaterialClass::Generic;
    policies.observe(material);
    require(policies.ordinary == 1, "Ordinary single-sided variant missing");
    material.doubleSided = true;
    material.coverageTexture.present = true;
    material.materialClass = AssetMaterialClass::Skin;
    policies.observe(material);
    require(policies.classes[unsigned(AssetMaterialClass::Skin)] == 64, "Coverage facing mask mismatch");

    SceneMaterialViewConfig config;
    config.capabilities = {0x10de, true, true, true, false, false, true};
    config.profile = ComputedMaterialViewProfile::ClipmapProbeFieldObjectShadows;
    const ComputedMaterialViewInputs lit{1, 0, 0, 1, 2};
    {
        SceneComputedMaterialView view;
        view.initialize(backend, config, policies, 2);
        view.prepare(original, desc, {{desc.fragmentShader, "mesh_bindless.frag.spv"}});
        require(view.diagnostics(0).fallback.empty(), "Bounded profile must skip unsupported programs");
        view.prepare(original, desc, paths);
        view.updateFrame(0, true, lit);
        view.updateFrame(1, false, lit);
        const auto alias = view.select(original, 0);
        require(alias && alias != original && view.select(original, 1) == original, "Frame slots must be independent");
        view.updateFrame(0, true, {1, 1, 0, 1, 2});
        require(view.select(original, 0) == original, "Isolation must use original");
        const auto stats = view.diagnostics(0);
        require(stats.pipelines == 1 && stats.requests == 3 && stats.selections == 1, "Selection counters mismatch");

        auto invalid = desc;
        invalid.depthBiasExact = true;
        invalid.depthBias = false;
        view.prepare(original, invalid, paths);
        const auto failed = view.diagnostics(0);
        require(!failed.fallback.empty() && !failed.pipelines, "Creation failure must retire earlier aliases");
        require(calls(backend, "createShaderModule") == 2 && calls(backend, "destroyShaderModule") == 2,
                "Temporary shader modules must be released on both paths");
        require(calls(backend, "destroyPipeline") == 1, "Rollback must release only the alias");
        view.prepare(original, desc, paths);
        require(view.select(original, 0) == original && !view.diagnostics(0).pipelines, "Failed configuration must stay disabled");
        view.reset();
        view.reset();
        require(!view.diagnostics(0).requests && calls(backend, "destroyPipeline") == 1, "Reset must be idempotent");

        config.profile = ComputedMaterialViewProfile::All;
        view.initialize(backend, config, policies, 1);
        view.prepare(original, desc, paths);
        view.updateFrame(0, true, lit);
        require(view.select(original, 0) != original, "Reinitialization must restore selection");
    }
    require(calls(backend, "destroyPipeline") == 2, "Destructor must release the rebuilt alias");
    backend.destroyPipeline(original);
    require(calls(backend, "createGraphicsPipeline") == calls(backend, "destroyPipeline"), "Pipeline count mismatch");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

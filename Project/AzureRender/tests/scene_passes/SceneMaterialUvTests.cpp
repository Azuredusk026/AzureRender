#include "render/scene_passes/SceneMaterialUv.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace azurerender;

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class Error, class F>
void expect(F&& operation, const char* message) {
    try {
        operation();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error(message);
}

std::size_t count(const rhi::NullRhi& backend, const char* name) {
    return static_cast<std::size_t>(std::count_if(backend.calls.begin(), backend.calls.end(),
        [name](const auto& call) { return call.name == name; }));
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected a test output directory");
    const auto root = std::filesystem::u8path(argv[1]);
    std::filesystem::create_directories(root);
    const auto make = [&](const char* name) {
        const auto path = root / name;
        std::ofstream data(path, std::ios::binary);
        data.write("test", 4);
        require(data.good(), "Failed to write the NullRhi shader fixture");
        return path.u8string();
    };
    const auto source = make("mesh_bindless_lighting.frag.spv");
    make("mesh_bindless_uvquad.frag.spv");
    const auto missing = make("shadow_bindless.frag.spv");
    const auto vertex = make("mesh.vert.spv");
    rhi::NullRhi backend;
    rhi::GraphicsPipelineDesc desc;
    const auto original = backend.createGraphicsPipeline(desc);
    const auto other = backend.createGraphicsPipeline(desc);
    AssetMaterial ordinary;
    AssetMaterial mirrored;
    mirrored.materialFeatures |= MaterialFeatureMirroredCoarseUv;
    {
        SceneMaterialUv uv;
        uv.initialize(backend, false);
        const auto module = uv.createShader(source);
        desc.fragmentShader = module;
        const auto& paths = uv.shaderPaths();
        require(paths.size() == 1 && paths.front().first == module && paths.front().second == source,
                "Shader path view must preserve the fragment program");
        const auto before = backend.calls.size();
        uv.prepare(original, desc);
        require(!uv.needed() && uv.select(ordinary, original) == original && backend.calls.size() == before,
                "Ordinary materials need no UV variants");
        expect<std::logic_error>([&] { (void)uv.select(mirrored, original); }, "Expected missing mapping");
        expect<std::invalid_argument>([&] { uv.requireClass(static_cast<AssetMaterialClass>(32)); },
                                      "Invalid class mask shift");
        uv.requireClass(AssetMaterialClass::Generic);
        desc.fragmentSpecialization = {{1, unsigned(AssetMaterialClass::Generic)}};
        uv.prepare(original, desc);
        const auto variant = uv.select(mirrored, original);
        require(variant && variant != original && uv.select(ordinary, original) == original,
                "Mirrored and ordinary materials must select different pipelines");
        require(paths.size() == 1 && count(backend, "destroyShaderModule") == 1, "Temporary shader was retained");
        desc.fragmentSpecialization = {{1, unsigned(AssetMaterialClass::Skin)}};
        uv.prepare(other, desc);
        require(uv.select(mirrored, other) == other, "Unrequested class must retain the original");
        require(uv.releaseShader(module) && paths.empty() && !uv.releaseShader(module), "Path retirement mismatch");
        uv.releaseVariants();
        require(count(backend, "destroyPipeline") == 1 && !uv.needed(), "Borrowed original was destroyed");

        uv.initialize(backend, false);
        uv.requireClass(AssetMaterialClass::Generic);
        desc.fragmentSpecialization = {{0, VK_TRUE}};
        desc.fragmentShader = uv.createShader(missing);
        uv.prepare(other, desc);
        require(uv.select(mirrored, other) == other, "Ordinary specialization must skip UV lookup");
        desc.fragmentSpecialization.clear();
        expect<std::runtime_error>([&] { uv.prepare(original, desc); }, "Missing shader must fail");
        expect<std::logic_error>([&] { (void)uv.select(mirrored, original); }, "Failure published an alias");
        desc.fragmentShader = uv.createShader(source);
        desc.depthBiasExact = true;
        const auto released = count(backend, "destroyShaderModule");
        expect<std::invalid_argument>([&] { uv.prepare(original, desc); }, "Expected backend failure");
        require(count(backend, "destroyShaderModule") == released + 1 && count(backend, "destroyPipeline") == 1,
                "Failed creation must free the temporary module and preserve the original");
        desc.depthBiasExact = false;
        uv.prepare(original, desc);
        require(uv.select(mirrored, original) != original, "Rebuild failed");
        uv.initialize(backend, true);
        require(paths.empty() && !uv.needed() && count(backend, "destroyPipeline") == 2,
                "Reinitialization must clear aliases, modules and policy");
        expect<std::runtime_error>([&] { (void)uv.readVertexProgram(vertex); }, "Missing reference camera program");
        uv.reset();
        uv.reset();
        uv.initialize(backend, false);
        require(uv.readVertexProgram(vertex).size() == 4, "Reference policy leaked across rebuild");
        const auto unknown = uv.createShader(make("mesh_early.frag.spv"));
        desc.fragmentShader = unknown;
        uv.requireClass(AssetMaterialClass::Generic);
        uv.prepare(original, desc);
        require(uv.select(mirrored, original) == original, "Early shader must keep the original pipeline");
    }
    require(count(backend, "destroyPipeline") == 2, "UV registry retired a borrowed pipeline");
    backend.destroyPipeline(original);
    backend.destroyPipeline(other);
    require(count(backend, "createGraphicsPipeline") == count(backend, "destroyPipeline"), "Pipeline leak");
    require(count(backend, "createShaderModule") == count(backend, "destroyShaderModule"), "Shader leak");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

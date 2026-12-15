#include "render/scene_passes/ScenePipelineRegistry.hpp"

#include "render/RecordingWorkerPool.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/VulkanRhi.hpp"

#include <stdexcept>
#include <utility>

namespace azurerender {

std::string ScenePipelineRegistry::meshVertexPath(std::string name) const {
    if (programs_.projectedSurface) name += programs_.indexed ? "_projected_bindless" : "_projected";
    if (programs_.computeSkinning) name += "_compute";
    return programs_.directory + "/" + name + ".vert.spv";
}

std::string ScenePipelineRegistry::fragmentPath(std::string file, bool materialProgram) const {
    return programs_.directory + sceneFragmentVariant(std::move(file), raster_.samples != VK_SAMPLE_COUNT_1_BIT,
        materialProgram && programs_.clipmap, materialProgram && programs_.probeField);
}

ScenePipelineRegistry::ScenePipelineRegistry(rhi::IRhi& backend, SceneMaterialSampling& sampling, Programs programs,
                               Raster raster, RecordingWorkerPool* workers)
    : backend_(backend), sampling_(sampling), programs_(std::move(programs)), raster_(raster), workers_(workers) {
    if (!raster.attachments || (raster.displayMask && raster.attachments < 3))
        throw std::invalid_argument("Missing scene color attachments");
    const auto& dir = programs_.directory;
    const bool indexed = programs_.indexed;
    const auto vertex = sampling_.readReferenceVertexProgram(meshVertexPath(programs_.objectShadows ? "mesh_object" : "mesh"));
    materialPath_ = fragmentPath(programs_.objectShadows
        ? (indexed ? "/mesh_object_bindless.frag.spv" : "/mesh_object.frag.spv")
        : (indexed ? "/mesh_bindless.frag.spv" : "/mesh.frag.spv"), true);
    std::string outlineName = programs_.outlineProjection ? "/outline_view_scaled" : "/outline";
    if (programs_.computeSkinning) outlineName += "_compute";
    if (programs_.outlineProjection && indexed) outlineName += "_bindless";
    const auto outlineVertex = sampling_.readReferenceVertexProgram(dir + outlineName + ".vert.spv");
    const auto outlinePath = fragmentPath(programs_.outlineProjection
        ? (indexed ? "/outline_view_scaled_bindless.frag.spv" : "/outline_view_scaled.frag.spv") : "/outline.frag.spv");
    const auto backgroundVertex = readBinaryFile(dir + "/background.vert.spv");
    const auto backgroundFragment = readBinaryFile(fragmentPath(indexed ? "/background_bindless.frag.spv" : "/background.frag.spv"));
    const auto shadowVertex = readBinaryFile(dir + (programs_.computeSkinning ? "/shadow_compute.vert.spv" : "/shadow.vert.spv"));
    shadowPath_ = dir + (indexed ? "/shadow_bindless.frag.spv" : "/shadow.frag.spv");

    // Only handles acquired by this batch participate in rollback.
    try {
        vertex_ = backend_.createShaderModule(vertex);
        fragment_ = sampling_.createMaterialShaderModule(materialPath_);
        outlineVertex_ = backend_.createShaderModule(outlineVertex);
        outlineFragment_ = sampling_.createUvShaderModule(outlinePath);
        backgroundVertex_ = backend_.createShaderModule(backgroundVertex);
        backgroundFragment_ = backend_.createShaderModule(backgroundFragment);
        shadowVertex_ = backend_.createShaderModule(shadowVertex);
        shadowFragment_ = sampling_.createUvShaderModule(shadowPath_);
    } catch (...) {
        releaseModules();
        throw;
    }
}

ScenePipelineRegistry::~ScenePipelineRegistry() { releaseModules(); }

void ScenePipelineRegistry::releaseModules() noexcept {
    if (shadowFragment_) sampling_.destroyUvShaderModule(shadowFragment_);
    if (shadowVertex_) backend_.destroyShaderModule(shadowVertex_);
    if (backgroundFragment_) backend_.destroyShaderModule(backgroundFragment_);
    if (backgroundVertex_) backend_.destroyShaderModule(backgroundVertex_);
    if (outlineFragment_) sampling_.destroyUvShaderModule(outlineFragment_);
    if (outlineVertex_) backend_.destroyShaderModule(outlineVertex_);
    if (fragment_) sampling_.destroyMaterialShaderModule(fragment_);
    if (vertex_) backend_.destroyShaderModule(vertex_);
}

VkPipelineLayout ScenePipelineRegistry::createLayout(VkDescriptorSetLayout sets, unsigned pushBytes) const {
    const rhi::PushConstantRangeDesc range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, pushBytes};
    return backend_.createPipelineLayout(sets, &range);
}

ScenePipelineRegistry::Description ScenePipelineRegistry::material(VkPipelineLayout layout) const {
    Description desc{};
    desc.layout = layout;
    desc.vertexShader = vertex_;
    desc.fragmentShader = fragment_;
    desc.vertexBindings = {{0, static_cast<unsigned>(sizeof(AssetVertex)), VK_VERTEX_INPUT_RATE_VERTEX},
                           {1, 0, VK_VERTEX_INPUT_RATE_VERTEX}};
    desc.vertexAttributes = {
        {0,
         VK_FORMAT_R32G32B32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, position))},
        {1,
         VK_FORMAT_R32G32B32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, normal))},
        {2,
         VK_FORMAT_R32G32B32A32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, tangent))},
        {3,
         VK_FORMAT_R32G32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, texcoord))},
        {4,
         VK_FORMAT_R32G32B32A32_UINT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, joints))},
        {5,
         VK_FORMAT_R32G32B32A32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, weights))},
        {6,
         VK_FORMAT_R32G32B32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, morph0))},
        {7,
         VK_FORMAT_R32G32B32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, morph1))},
        {8, VK_FORMAT_R32_SFLOAT,
         static_cast<std::uint32_t>(offsetof(AssetVertex, browMask))},
        {9,VK_FORMAT_R32G32B32A32_SFLOAT,0,1},
    };
    desc.colorAttachmentCount = raster_.attachments;
    desc.colorWriteMasks.assign(raster_.attachments, 0xf);
    if (raster_.displayMask) desc.colorWriteMasks[2] = VK_COLOR_COMPONENT_R_BIT;
    desc.renderPass = raster_.scene;
    desc.rasterizationSamples = raster_.samples;
    desc.minSampleShading = raster_.samples != VK_SAMPLE_COUNT_1_BIT ? 1.F : 0.F;
    desc.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    desc.depthTest = raster_.depthTest;
    desc.cullMode = raster_.faceCulling ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    desc.alphaBlend = false;
    desc.depthWrite = true;
    return desc;
}

ScenePipelineRegistry::Description ScenePipelineRegistry::outline(const Description& base) const {
    auto desc = base;
    const auto& attributes = base.vertexAttributes;
    desc.vertexShader = outlineVertex_;
    desc.fragmentShader = outlineFragment_;
    desc.vertexAttributes = {attributes.at(0), attributes.at(1), attributes.at(4),
                             attributes.at(5), attributes.at(6), attributes.at(7)};
    if (programs_.outlineProjection) {
        desc.vertexAttributes.push_back(attributes.at(2));
        desc.vertexAttributes.push_back(attributes.at(3));
    }
    desc.cullMode = VK_CULL_MODE_FRONT_BIT;
    desc.alphaBlend = false;
    desc.depthWrite = false;
    return desc;
}

void ScenePipelineRegistry::createFacing(Facing& output, const Description& base) const {
    createFamilies(output, base, nullptr, nullptr);
}

void ScenePipelineRegistry::createOpaqueAndDepth(Facing& color, const Description& main,
                                    Facing& depth, const Description& snapshot) const {
    createFamilies(color, main, &depth, &snapshot);
}

void ScenePipelineRegistry::createFamilies(Facing& color, const Description& main, Facing* depth,
                              const Description* snapshot) const {
    if (color != Facing{} || (depth && (*depth != Facing{} || depth == &color)))
        throw std::logic_error("Facing pipelines require distinct empty destinations");
    bool parallel = false;
#if !defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS) && !defined(AZURE_DEFAULT_ISOLATION_VARIANTS)
    parallel = workers_ && dynamic_cast<rhi::VulkanRhi*>(&backend_) && !sampling_.needsUv()
        && !sampling_.needsCoverage() && !sampling_.needsBlend() && !sampling_.needsFallback()
        && !sampling_.needsDepthVariants();
#endif
    std::vector<RecordingWorkerPool::Task> tasks;
    std::array<Facing, 2> pending{};
    try {
        // Interleave programs. The worker pool joins all tasks before propagating errors.
        for (unsigned facing = 0; facing < 4; ++facing) {
            for (unsigned family = 0; family < (depth ? 2U : 1U); ++family) {
                auto desc = family ? *snapshot : main;
                desc.frontFace = (facing & 1U) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                desc.cullMode = facing >= 2 || !raster_.faceCulling ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                auto& output = pending[family][facing];
                if (parallel) {
                    tasks.emplace_back([this, target = &output, desc = std::move(desc)](std::size_t) {
                        *target = backend_.createGraphicsPipeline(desc);
                    });
                } else output = sampling_.createMaterialGraphicsPipeline(desc);
            }
        }
        if (!tasks.empty()) workers_->runWithCaller(std::move(tasks));
    } catch (...) {
        for (auto& family : pending) for (auto pipeline : family)
            if (pipeline) backend_.destroyPipeline(pipeline);
        throw;
    }
    color = pending[0];
    if (depth) *depth = pending[1];
}

VkPipeline ScenePipelineRegistry::createBackground(const Description& base) const {
    auto desc = base;
    desc.vertexShader = backgroundVertex_;
    desc.fragmentShader = backgroundFragment_;
    desc.vertexStride = 0;
    desc.vertexBindings.clear();
    desc.vertexAttributes.clear();
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.depthTest = desc.depthWrite = false;
    return sampling_.createMaterialUvGraphicsPipeline(desc);
}

VkPipeline ScenePipelineRegistry::createResolve(VkPipelineLayout layout) const {
    Description desc{};
    desc.vertexShader = backgroundVertex_;
    desc.renderPass = raster_.scene;
    desc.layout = layout;
    desc.colorAttachmentCount = raster_.attachments;
    desc.colorWriteMasks.assign(raster_.attachments, 0xf);
    if (raster_.displayMask) desc.colorWriteMasks[2] = VK_COLOR_COMPONENT_R_BIT;
    desc.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.depthTest = desc.depthWrite = true;
    desc.depthCompare = VK_COMPARE_OP_ALWAYS;
    desc.alphaBlend = false;
    desc.fragmentShader = backend_.createShaderModule(readBinaryFile(programs_.directory + "/opaque_ssr_resolve.frag.spv"));
    VkPipeline result{};
    try {
        result = backend_.createGraphicsPipeline(desc);
    } catch (...) {
        backend_.destroyShaderModule(desc.fragmentShader);
        throw;
    }
    backend_.destroyShaderModule(desc.fragmentShader);
    return result;
}

ScenePipelineRegistry::ShadowPipelines ScenePipelineRegistry::createShadows(const Description& base, ShadowPass target) const {
    auto desc = base;
    const auto& attributes = base.vertexAttributes;
    desc.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    desc.minSampleShading = 0;
    desc.vertexShader = shadowVertex_;
    desc.fragmentShader = shadowFragment_;
    desc.vertexAttributes = {attributes.at(0), attributes.at(3), attributes.at(4),
                             attributes.at(5), attributes.at(6), attributes.at(7)};
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.depthBias = true;
    desc.depthBiasConstant = target.object ? 8.F : 1.25F;
    desc.depthBiasSlope = target.object ? 0.F : 1.75F;
    desc.depthBiasExact = target.object && backend_.supportsExactDepthBias();
    desc.depthTest = desc.depthWrite = true;
    desc.alphaBlend = false;
    desc.colorAttachmentCount = 0;
    desc.colorWriteMasks.clear();
    desc.renderPass = target.pass;
    if (target.object && target.referenceVisibility) desc.vertexSpecialization.push_back({8, VK_TRUE});
    ShadowPipelines result;
    try {
        result.shaded = sampling_.createMaterialUvGraphicsPipeline(desc);
        auto depth = desc;
        depth.fragmentShader = VK_NULL_HANDLE;
        result.depth = sampling_.createMaterialUvGraphicsPipeline(depth);
        if (sampling_.needsCoverage()) result.coverage = sampling_.createCoverageGraphicsPipeline(desc, shadowPath_);
        return result;
    } catch (...) {
        if (result.depth) backend_.destroyPipeline(result.depth);
        if (result.shaded) backend_.destroyPipeline(result.shaded);
        throw;
    }
}
} // namespace azurerender

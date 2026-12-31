#include "ReloadFixture.hpp"

#include "assets/MaterialData.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RenderViewService.hpp"
#include "render/SubmissionRetirement.hpp"
#include "render/reload/ComputeProgram.hpp"
#include "resources/BinaryFile.hpp"
#include "resources/ResourceLocator.hpp"
#include "rhi/VulkanPipelineCache.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "../support/VulkanComputeFixture.hpp"

using namespace reload_test;
namespace {
using Pixels = std::vector<unsigned char>;
using Clock = std::chrono::steady_clock;

std::size_t differences(const Pixels& a, const Pixels& b) {
    require(a.size() == 96 * 64 * 4 && a.size() == b.size(), "Incomplete view readback");
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.size(); i += 4)
        count += !std::equal(a.begin() + i, a.begin() + i + 4, b.begin() + i);
    return count;
}

// A real fence protects command buffer reuse. Hold the host completion
// notification until after publication to exercise deferred resource retirement.
struct Frame {
    test::VulkanComputeFixture& host;
    VkCommandBuffer cmd{};
    VkFence fence{};
    bool pending = false;
    explicit Frame(test::VulkanComputeFixture& host) : host(host) {
        VkFenceCreateInfo create{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        test::vkRequire(vkCreateFence(host.device, &create, nullptr, &fence), "fence");
    }
    void allocate() {
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandPool = host.pool;
        allocation.commandBufferCount = 1;
        test::vkRequire(vkAllocateCommandBuffers(host.device, &allocation, &cmd), "allocate");
    }
    void wait() {
        if (!pending) return;
        test::vkRequire(vkWaitForFences(host.device, 1, &fence, VK_TRUE, UINT64_MAX), "complete");
        vkFreeCommandBuffers(host.device, host.pool, 1, &cmd);
        cmd = VK_NULL_HANDLE;
        pending = false;
    }
    void submit(RenderGraph& graph) {
        wait();
        allocate();
        test::vkRequire(vkResetFences(host.device, 1, &fence), "reset");
        VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        test::vkRequire(vkBeginCommandBuffer(cmd, &info), "begin");
        rhi::VulkanCommandRecorder recorder(cmd);
        graph.execute(&recorder);
        test::vkRequire(vkEndCommandBuffer(cmd), "end");
        VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submission.commandBufferCount = 1;
        submission.pCommandBuffers = &cmd;
        test::vkRequire(vkQueueSubmit(host.queue, 1, &submission, fence), "submit");
        pending = true;
    }
    ~Frame() {
        wait();
        if (cmd) vkFreeCommandBuffers(host.device, host.pool, 1, &cmd);
        vkDestroyFence(host.device, fence, nullptr);
    }
};

void checkCompute(rhi::IRhi& backend, Workspace& workspace) {
    struct Layout {
        rhi::IRhi& rhi;
        VkDescriptorSetLayout set{};
        VkPipelineLayout layout{};
        ~Layout() {
            if (layout) rhi.destroyPipelineLayout(layout);
            if (set) rhi.destroyDescriptorSetLayout(set);
        }
    } handles{backend};
    handles.set = backend.createDescriptorSetLayout({
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}});
    handles.layout = backend.createPipelineLayout(handles.set, nullptr);
    const auto kernel = workspace.sources / "shadow_bounds.comp";
    const auto source = read(kernel);
    const auto changed = replace(source, "vec4 depths=textureGather", "vec4 depths=0.8*textureGather");
    SubmissionRetirement retired;
    const std::string output = "shadow_bounds.comp.spv";
    ComputeProgram program(backend, handles.layout, readBinaryFile((workspace.binaries / output).u8string()));
    const auto* service = program.watch(workspace.options, output, retired);
    const auto until = [&](auto predicate) {
        const auto deadline = Clock::now() + 10s;
        while (!predicate(service->status())) {
            program.poll(9);
            require(Clock::now() < deadline, service->diagnostics().query().dump());
            std::this_thread::sleep_for(2ms);
        }
    };
    until([](const auto& s) { return s.ready; });
    const auto first = program.handle();
    save(kernel, changed);
    until([](const auto& s) { return s.generation == 1; });
    const auto second = program.handle();
    retired.complete(8);
    require(second != first && retired.pending() == 1, "Compute generation did not retire by serial");
    retired.complete(9);
    save(kernel, replace(changed, "local_size_x=4", "local_size_x=8"));
    until([](const auto& s) { return s.failures == 1; });
    const auto diagnostic = service->diagnostics().query().at("entries").at(0);
    require(second == program.handle() && !retired.pending() &&
            diagnostic["code"] == "ShaderInterface" && diagnostic["line"] == 5, diagnostic.dump());
    save(kernel, source);
    until([](const auto& s) { return s.generation == 2; });
    require(service->diagnostics().query()["entries"].empty(), "Compute diagnostic survived recovery");
    std::cout << "computePublished=2 computeRejected=1 computeLine=5 retiredCompute=0\n";
}

void run(test::VulkanComputeFixture& host, Workspace& workspace) {
    const auto material = workspace.root / "surface.azurematerial";
    MaterialData data;
    data.typeId = "azure.pbr";
    data.parameterOverride = true;
    data.parameters["baseColor"] = {1.0, 0.25, 0.1, 1.0};
    const auto red = data.encode().dump(2);
    save(material, red);
    const auto fragment = workspace.sources / "view_resolve.frag";
    const auto original = read(fragment);
    const auto inverted = replace(original, "outputColor=vec4(value,1.0);", "outputColor=vec4(1.0-value,1.0);");
    const auto initialBinary = read(workspace.binaries / "view_resolve.frag.spv");
    ResourceLocator locator;
    const auto model = locator.publicAsset("scene_inspector/assets/cube.gltf");
    rhi::VulkanPipelineCache cache(host.device, host.physical, {});
    rhi::VulkanRhiOptions options;
    options.pipelineCache = cache.handle();
    options.loadedCacheBytes = 0;
    options.enabledFeatures = host.enabledFeatures;
    rhi::VulkanRhi backend(host.device, host.physical, host.queue, host.pool, host.allocator, options);
    checkCompute(backend, workspace);
    RecordingWorkerPool workers(3);
    RenderContext base;
    base.rhi = &backend;
    base.preparationWorkers = &workers;
    base.allocator = &host.allocator;
    base.device = host.device;
    base.physicalDevice = host.physical;
    base.graphicsQueueFamily = host.family;
    base.descriptorLimits = host.properties.limits;
    base.renderExtent = base.swapchainExtent = {96, 64};
    base.shadowMapSize = 128;
    base.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    base.depthFormat = base.shadowFormat = VK_FORMAT_D32_SFLOAT;
    base.shaderDirectory = workspace.binaries.u8string();
    base.rampAtlasPath = locator.rampAtlas().u8string();
    base.cullingEnabled = false;
    unsigned drainCalls = 0;
    Frame frame(host);
    RenderViewService views(base, [](const auto&) { return std::make_unique<CharacterSceneRenderer>(); },
                            [&] { ++drainCalls; frame.wait(); });
    RenderViewDescriptor desc;
    desc.rendererId = "character";
    desc.extent = base.renderExtent;
    desc.settings.antiAliasing = 0;
    desc.settings.faceSdfFeature = desc.settings.showcasePlatformFeature = false;
    desc.settings.characterPresentation.platformEnabled = desc.settings.innerOutlineEnabled = false;
    desc.settings.cameraView = CameraViewDescriptor{};
    desc.settings.cameraView->position = desc.cameraPosition;
    desc.settings.cameraView->target = desc.cameraTarget;
    desc.scene.resources.push_back({"asset", model.u8string()});
    for (const auto& slot : materialSlotIds(loadGltfAsset(model.u8string())))
        desc.scene.resources.front().materials[slot] = {material.u8string(), "before", {}};
    scene::SceneNodeDesc node;
    node.id = "object";
    node.resourceId = "asset";
    desc.scene.nodes.push_back(node);
    const auto view = views.create(desc);
    views.watch(view, workspace.options);
    const auto* service = views.reload(view);
    const auto& status = service->status();
    auto errors = [&] { return service->diagnostics().query().at("entries"); };
    std::uint64_t serial = 0;
    const auto step = [&](bool force = false) {
        frame.wait();
        if (force) views.request(view);
        SceneFrameData scene;
        RenderGraph graph;
        views.schedule(graph, scene, base, ++serial);
        if (!graph.passes().empty()) {
            std::string problem;
            if (!graph.compile(problem)) throw std::runtime_error(problem);
            frame.submit(graph);
        }
        require(views.submitted(serial), "Missing submission");
    };
    const auto pixels = [&] {
        frame.wait();
        views.complete(serial);
        return views.readPixels(view);
    };
    const auto until = [&](auto predicate) {
        const auto deadline = Clock::now() + 25s;
        while (!predicate()) {
            step();
            if (Clock::now() > deadline)
                throw std::runtime_error("GPU reload timed out " + errors().dump());
            std::this_thread::sleep_for(2ms);
        }
    };

    step(true);
    const auto initial = pixels();
    until([&] { return status.ready; });
    step(true);
    save(fragment, inverted);
    until([&] { return status.generation == 1 || status.failures; });
    require(status.generation == 1 && views.describe(view).at("retiredPrograms") == 1,
            "No deferred resolve pipeline " + errors().dump());
    const auto changed = pixels();
    const auto shaderPixels = differences(initial, changed);
    require(shaderPixels && views.describe(view).at("retiredPrograms") == 0, "Resolve did not change or retire");
    const auto line = 1 + std::count(inverted.begin(), inverted.begin() + inverted.find("outputColor=vec4(1.0-value"), '\n');
    save(fragment, replace(inverted, "outputColor=vec4(1.0-value,1.0);", "outputColor= + ;"));
    until([&] { return status.failures == 1; });
    const auto syntax = errors().at(0);
    require(syntax["line"] == line && syntax["code"] == "ShaderSyntax" &&
            fs::equivalent(fs::u8path(syntax.at("path").get<std::string>()), fragment), syntax.dump());
    step(true);
    require(!differences(changed, pixels()), "Syntax error replaced live pixels");
    save(fragment, replace(inverted, "layout(binding=0)", "layout(binding=6)"));
    until([&] { return status.failures == 2; });
    require(errors()[0]["code"] == "ShaderInterface" && errors()[0]["line"] == 8, errors().dump());
    step(true);
    require(!differences(changed, pixels()), "Layout error replaced live pixels");
    save(fragment, original);
    until([&] { return status.generation == 2; });
    require(errors().empty() && !differences(initial, pixels()), "Shader repair failed");

    data.parameters["baseColor"] = {0.05, 0.35, 1.0, 1.0};
    step(true);
    save(material, data.encode().dump(2));
    until([&] { return status.generation == 3 || status.failures > 2; });
    require(status.generation == 3 && views.describe(view).at("retired") == 1, "Material reload " + errors().dump());
    const auto blue = pixels();
    const auto materialPixels = differences(initial, blue);
    require(materialPixels && views.describe(view).at("retired") == 0, "Material did not change or retire");
    save(material, "{\n  \"schemaVersion\": !\n}");
    until([&] { return status.failures == 3; });
    require(errors()[0]["line"] == 2 && errors()[0]["source"] == "material.reload", errors().dump());
    step(true);
    require(!differences(blue, pixels()), "Broken material replaced live pixels");
    save(material, red);
    until([&] { return status.generation == 4; });
    require(errors().empty() && !differences(initial, pixels()), "Material repair failed");
    require(status.compilations == 4 && read(workspace.binaries / "view_resolve.frag.spv") == initialBinary,
            "Unrelated programs compiled, or original binary changed");
    std::cout << "shaderPixels=" << shaderPixels << " materialPixels=" << materialPixels
              << " errorDelta=0 restoreDelta=0 diagnostics=0 published=" << status.generation
              << " failures=" << status.failures << " syntaxLine=" << line
              << " interfaceLine=8 materialLine=2 retired=0\n";
    views.clear();
    require(!drainCalls, "Live reload tried to drain the device");
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected shader catalog");
    Workspace workspace(argv[1], {"view_resolve.frag.spv", "shadow_bounds.comp.spv"});
    test::VulkanComputeFixture host(true);
    run(host, workspace);
    require(!host.allocator.statistics().liveImages && !host.allocator.statistics().liveBuffers, "GPU leak");
    host.close();
    require(!host.errors.load(), "Validation errors during live reload or shutdown");
    workspace.checkRetirement();
    std::cout << "validationErrors=0 liveImages=0 liveBuffers=0 temporaryDirectories=0\n";
    return 0;
} catch (const std::exception& problem) {
    std::cerr << problem.what() << '\n';
    return 1;
}

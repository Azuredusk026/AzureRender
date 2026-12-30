#include "assets/Layered2DState.hpp"
#include "render/features/screen_effects/DisplayBindings.hpp"
#include "render/features/screen_effects/ScreenComposition.hpp"
#include "render/RenderSettings.hpp"
#include "render/ViewRenderer.hpp"
#include "render/UniversalFrameData.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"
#include "render/RenderTargetPool.hpp"
#include "rhi/NullRhi.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace azurerender;
namespace {
void require(bool condition, const char* error) {
    if (!condition) throw std::runtime_error(error);
}

void checkBindings(rhi::NullRhi& backend, const char* path) {
    RenderTargetPool targets(backend, backend.allocator(),
        {{48, 32}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM}, 1);
    const auto& target = targets.at(0);
    const auto layout = DisplayBindings::createLayout(backend);
    const auto sampler = backend.createSampler({});
    const DisplayImages images{target, sampler, target.depthView, sampler, nullptr, nullptr, 0};
    const auto live = [&] { return backend.allocator().statistics().liveImages; };
    const auto original = live();
    {
        DisplayBindings bindings(backend, layout, 2);
        bindings.prepare(0, images, {}, {});
        const auto first = bindings.descriptor(0, false);
        const auto firstBloom = bindings.descriptor(0, true);
        require(first && first != firstBloom && live() == original + 1, "Two display modes share one LUT");
        backend.descriptorImageWrites.clear();
        ColorGradingLutSettings sunset;
        sunset.asset = path;
        bindings.prepare(1, images, {}, sunset);
        require(live() == original + 2, "The submitted slot must retain its LUT");
        for (auto& write : backend.descriptorImageWrites)
            require(write.set != first && write.set != firstBloom, "Overwrote a submitted descriptor");
        bindings.prepare(0, images, {}, sunset);
        require(live() == original + 1, "Release the old LUT after its last reader");
        const auto current = bindings.lut().view();
        backend.descriptorImageWrites.clear();
        // A separate sampled view stands in for the scene-linear output.
        DisplayImages staged = images;
        staged.sceneGraded = target.normalView;
        bindings.prepare(0, staged, {}, sunset);
        unsigned checked = 0;
        for (const auto& write : backend.descriptorImageWrites) {
            if (write.binding != 3) continue;
            require(write.view == (write.set == first ? staged.sceneGraded : target.colorView),
                    "Display reads the scene-grade output while its producer still samples the source");
            ++checked;
        }
        require(checked == 2 && current == bindings.lut().view(), "Expected one input per grade stage");
        sunset.asset += ".missing";
        bool failed = false;
        try { bindings.prepare(1, images, {}, sunset); }
        catch (const std::exception&) { failed = true; }
        require(failed && current == bindings.lut().view(), "Failed replacement preserves the published LUT");
    }
    require(live() == original, "Display bindings leaked images");
    backend.destroySampler(sampler);
    backend.destroyDescriptorSetLayout(layout);
}

void checkComposition(rhi::NullRhi& backend) {
    RenderTargetPool targets(backend, backend.allocator(),
        {{48, 32}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM}, 5);
    std::string draws;
    const auto layer = [&](char ch) { return [&, ch](rhi::ICommandRecorder&) { draws += ch; }; };
    ScreenOutput surface;
    surface.image = targets.at(0).color.image;
    surface.extent = surface.display.extent = {48, 32};
    surface.layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    surface.hud = layer('U');
    surface.interfacePass = [&] { draws += 'I'; };
    surface.present = true;
    ScreenComposition plan;
    plan.display.draw = layer('D');
    plan.filters = {{"chromatic", targets.at(1).color.image, layer('C')},
                    {"movement", targets.at(2).color.image, layer('M')}};
    plan.overlays = {{layer('A'), {}}, {layer('B'), {}}};
    const auto run = [&] {
        draws.clear();
        RenderGraph graph;
        plan.schedule(graph, surface);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
    };
    run();
    require(draws == "DCMABUI", "Filter, overlay and UI order");
    plan.history = {FrameHoldAction::Capture, targets.at(3).color.image, false, layer('H')};
    run();
    require(draws == "DCMABI", "Frame hold must exclude the HUD");
    plan.history.action = FrameHoldAction::Replay;
    bool rejected = false;
    try { run(); } catch (const std::logic_error&) { rejected = true; }
    require(rejected, "Rejected hold is unavailable until submitted");
    plan.history.initialized = true;
    surface.viewport = targets.at(4).color.image;
    run();
    require(draws == "HI", "Replay consumes the held scene without reapplying effects");
}

struct Textures {
    std::filesystem::path folder = std::filesystem::temp_directory_path() /
        ("azure-screen-stack-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::vector<std::filesystem::path> files;
    Textures() { require(std::filesystem::create_directory(folder), "Screen fixture directory unavailable"); }
    ~Textures() {
        std::error_code ec;
        for (const auto& path : files) std::filesystem::remove(path, ec);
        std::filesystem::remove(folder, ec);
    }
    std::filesystem::path make(unsigned w, unsigned h) {
        const auto path = folder / (std::to_string(files.size()) + ".ppm");
        files.push_back(path);
        std::ofstream stream(path, std::ios::binary);
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream << "P6\n" << w << " " << h << "\n255\n" << std::string(w * h * 3, 'x');
        return path;
    }
};

ScreenSample sampleImage(RenderGraph& graph, const char* name, const SceneTarget& target) {
    rhi::ImageBarrierDesc state{};
    state.image = target.color.image;
    state.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    state.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return {target.colorView, graph.importImage(name, state, target.colorView)};
}

class OpaqueProducer final : public ISceneRenderer {
public:
    explicit OpaqueProducer(const SceneTarget& target) : target_(target) {}
    std::uint64_t lastCommit = 0;
    unsigned commits = 0, cancellations = 0;
    void onFrameSubmitted(std::uint64_t serial) noexcept override { lastCommit = serial; ++commits; }
    void onFrameAbandoned() noexcept override { ++cancellations; }
    std::string_view rendererId = "opaque-producer";
    std::string_view name() const noexcept override { return rendererId; }
    SceneRendererCapabilities capabilities() const override { return {false, false, {"Beauty"}}; }
    void onLoad(const RenderContext&) override {}
    void onUnload(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData&) override {}
    void recordScene(const RenderContext&) override {}
    void registerViewPasses(RenderGraph& graph, const SceneGraphResources&, const RenderContext&,
                            RenderGraphBlackboard& board) override {
        require(board.require(kRendererProfile).enables("screen-blackout"), "Missing active screen profile");
        board.publish(universal::opaqueColor, sampleImage(graph, "snapshot-for-this-view", target_).resource);
    }
private:
    const SceneTarget& target_;
};

void checkLifecycle(rhi::NullRhi& backend, const char* shaders) {
    RenderTargetPool targets(backend, backend.allocator(),
        {{48, 32}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM}, 4);
    const auto layoutCount = [&](const char* name) {
        return std::count_if(backend.calls.begin(), backend.calls.end(), [&](const auto& c){ return c.name == name; });
    };
    const auto initialLayouts = layoutCount("createDescriptorSetLayout");
    const auto initialReleases = layoutCount("destroyDescriptorSetLayout");
    const auto sampler = backend.createSampler({});
    rhi::RenderPassDesc desc;
    desc.attachments.push_back({VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true});
    const auto pass = backend.createRenderPass(desc);
    RenderSettings settings;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.renderExtent = {48, 32};
    context.shaderDirectory = shaders;
    context.shadowImage = targets.at(1).depth.image;
    context.shadowImageView = targets.at(1).depthView;
    context.shadowSampler = sampler;
    context.depthFormat = context.shadowFormat = VK_FORMAT_D32_SFLOAT;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.computeShaders = true;
    context.rgba16fStorageImage = true;
    ScreenConfiguration config;
    config.passes = {pass, pass, true};
    config.sampler = sampler;
    config.format = VK_FORMAT_R8G8B8A8_UNORM;
    config.extent = context.renderExtent;
    config.bloom.levels = 4;
    config.bloom.spread = .5F;
    config.bloom.budget = 4ULL * 1024 * 1024;
    config.bloom.reconstruction = BloomReconstruction::ProgressiveWide;
    ViewRenderer renderer({"limited", {"display", "frame-hold"}});
    renderer.openScreen(context, targets, config);
    SceneFrameData frame;
    frame.renderSettings = &settings;
    ScreenFrameInput screen;
    screen.output.image = targets.at(1).color.image;
    screen.output.extent = screen.output.display.extent = context.renderExtent;
    screen.output.display.renderPass = pass;
    screen.output.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    screen.effects.frameHold = true;
    screen.effects.chromatic = ScreenEffectInputs::Chromatic{"absent.png", "absent.png", 1.F};
    screen.hold = {55, 48, 32, 9};
    ViewFrameInput input{frame, context, targets, nullptr, nullptr, nullptr, {}, {}, &screen};
    const auto record = [&](bool submit, bool capture, int expectedDraws = -1) {
        RenderGraph graph;
        renderer.prepareFrame(input);
        const auto calls = backend.calls.size();
        renderer.renderFrame(input, graph);
        const auto& passes = graph.passes();
        const auto stages = std::count_if(passes.begin(), passes.end(), [](const auto& p) {
            return p.name.find("bloom-progressive-") == 0;
        });
        const auto& bloom = renderer.screenStatus().bloom;
        require(stages == (bloom.appliedLevels ? 4 * bloom.appliedLevels - 3 : 0), "Stale bloom pass or output");
        const auto order = std::count_if(passes.begin(), passes.end(),
                                         [](const auto& p) { return p.name == "scene-linear-grade"; });
        const bool sceneLinear = settings.grade.sceneLinear && !settings.diagnosticView &&
                                 screen.bloom != DisplayPipelines::Bloom::Isolated;
        require(order == int(sceneLinear), "Incorrect linear grade pass selection");
        require(capture == std::any_of(passes.begin(), passes.end(), [](const auto& p) {
            return p.name == "hold-scene-color"; }), "Unexpected hold history after submission or cancellation");
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        rhi::NullCommandRecorder commands;
        graph.execute(&commands);
        if (expectedDraws >= 0)
            require(std::count_if(commands.calls.begin(), commands.calls.end(),
                    [](const auto& call) { return call.name == "draw"; }) == expectedDraws,
                    "Unexpected screen layer count");
        for (auto i = calls; i < backend.calls.size(); ++i)
            require(backend.calls[i].name.find("create") == std::string::npos, "Created a resource during recording");
        if (submit) renderer.submitted(input, ++screen.submitted);
        else renderer.abandoned(input);
    };
    record(false, true);
    record(true, true);
    record(true, false);
    ++screen.hold.revision;
    record(false, true);
    --screen.hold.revision;
    record(true, false);
    screen.effects.frameHold = false;
    screen.completed = screen.submitted;
    record(true, false);
    settings.grade.sceneLinear = true;
    const auto imagesBefore = backend.allocator().statistics().liveImages;
    record(false, false);
    const auto stagedImages = backend.allocator().statistics().liveImages;
    require(stagedImages == imagesBefore + context.maxFramesInFlight, "Expected one HDR image per slot");
    screen.bloom = DisplayPipelines::Bloom::Disabled;
    record(true, false);
    screen.bloom = DisplayPipelines::Bloom::Isolated;
    record(true, false);
    screen.bloom = DisplayPipelines::Bloom::Scene;
    settings.diagnosticView = 2;
    record(false, false);
    settings.diagnosticView = 0;
    record(true, false);
    require(stagedImages == backend.allocator().statistics().liveImages, "Reallocating the same HDR targets");
    settings.grade.sceneLinear = false;
    screen.completed = screen.submitted;
    renderer.configure(RendererProfile::named("standard-3d"));
    bool failed = false;
    try { renderer.prepareFrame(input); } catch (const std::exception&) { failed = true; }
    require(failed, "Enabling chromatic must resolve the deliberately missing texture");
    screen.effects.chromatic.reset();
    record(true, false);
    Textures textures;
    const auto ramp = textures.make(32, 32), time = textures.make(64, 1), flow = textures.make(32, 18);
    auto& fx = screen.effects;
    fx.blackout = ScreenEffectInputs::Blackout{ramp, time, .5F};
    fx.chromatic = ScreenEffectInputs::Chromatic{textures.make(256, 256), time, .5F};
    fx.move = ScreenEffectInputs::Move{textures.make(1, 32), time, flow, textures.make(32, 1), .5F};
    fx.signal = ScreenEffectInputs::Signal{ramp, ramp, flow, time, {}};
    fx.glitch = ScreenEffectInputs::Glitch{time, .5F};
    fx.noiseOpacity = .5F;
    OpaqueProducer source(targets.at(2));
    input.scene = &source;
    screen.secondaryViews = [&](RenderGraph& graph) { return sampleImage(graph, "other-camera", targets.at(3)); };
    screen.completed = screen.submitted;
    record(true, false, 7);
    require(source.commits == 1 && source.lastCommit == screen.submitted && !source.cancellations,
            "A submitted screen must publish its source scene with the same serial");
    const auto allocated = backend.allocator().statistics().liveImages;
    // Replace a texture while its last reader is pending. Abandoning the
    // replacement cannot release the old descriptor or extend its retirement.
    context.currentFrame = 1;
    fx.blackout->ramp = textures.make(32, 32);
    record(false, false, 7);
    require(source.commits == 1 && source.cancellations == 1 && source.lastCommit == screen.submitted,
            "A discarded screen must abandon only the pending scene");
    require(backend.allocator().statistics().liveImages > allocated, "Released a pending blackout input");
    screen.completed = screen.submitted;
    record(true, false, 7);
    require(backend.allocator().statistics().liveImages == allocated, "Failed to retire blackout inputs");
    screen.secondaryViews = {};
    input.scene = nullptr;
    screen.completed = screen.submitted;
    record(true, false, 5);
    require(source.commits == 2 && source.cancellations == 1 && source.lastCommit + 1 == screen.submitted,
            "A screen without a scene cannot republish a previous source");
    const auto& bloom = renderer.screenStatus().bloom;
    require(bloom.appliedLevels == 3 && bloom.fallback.empty(), "Expected 48, 12 and 3 pixel bloom levels");
    require(bloom.scatter() == .5F, "Progressive weights must retain the exact midpoint");
    std::ostringstream capture, identity;
    bloom.writeCapture(capture, {});
    bloom.appendCaptureKey(identity, {});
    require(capture.str().find("\"reconstruction\": 2") != std::string::npos &&
            capture.str().find("\"resolution\": 1") != std::string::npos &&
            identity.str().find("|progressiveBloom|2|1|3|0.5") != std::string::npos,
            "Progressive capture identity requires mode, resolution, bands and effective spread");
    screen.completed = screen.submitted;
    renderer.configure({"display-alone", {"display"}});
    record(true, false);
    require(!bloom.appliedLevels, "Retired bloom source published in a display-only profile");
    screen.completed = screen.submitted;
    renderer.configure({"display-glow", {"bloom", "display"}});
    screen.bloom = DisplayPipelines::Bloom::Disabled;
    record(true, false);
    require(!bloom.appliedLevels, "Disabled bloom was sampled");
    screen.completed = screen.submitted;
    screen.bloom = DisplayPipelines::Bloom::Scene;
    record(true, false);
    require(bloom.appliedLevels == 3, "Failed to re-enter the prepared bloom profile");
    renderer.closeScreen();

    ViewRenderer automatic;
    automatic.openScreen(context, targets, config);
    input.scene = &source;
    screen.effects = {};
    screen.bloom = DisplayPipelines::Bloom::Disabled;
    source.rendererId = "pathtracing";
    automatic.prepareFrame(input);
    require(automatic.profile().id == "pathtracing" && !automatic.profile().enables("screen-glitch"),
            "Path tracing selected an incompatible secondary camera");
    bool rejected = false;
    try { automatic.configure({"minimal", {"display"}}); } catch (const std::logic_error&) { rejected = true; }
    require(rejected && automatic.profile().id == "pathtracing", "Replaced a pending profile");
    rejected = false;
    try { automatic.openScreen(context, targets, config); } catch (const std::logic_error&) { rejected = true; }
    require(rejected, "Replaced pending attachments");
    automatic.abandoned(input);
    // Exercise layer precedence without requesting any texture uploads.
    settings.diagnosticView = 1;
    screen.layers = std::make_shared<Layered2DScene>();
    automatic.prepareFrame(input);
    require(automatic.profile().id == "layered-2d", "Layered screen profile not selected");
    automatic.abandoned(input);
    screen.layers.reset();
    settings.diagnosticView = 0;
    source.rendererId = "opaque-producer";
    automatic.prepareFrame(input);
    require(automatic.profile().id == "standard-3d", "Screen did not return to standard 3D");
    automatic.abandoned(input);
    automatic.configure({"minimal", {"display"}});
    automatic.prepareFrame(input);
    require(automatic.profile().id == "minimal", "Overrode explicit feature selection");
    automatic.abandoned(input);
    automatic.closeScreen();
    backend.destroyRenderPass(pass);
    backend.destroySampler(sampler);
    const auto acquired = layoutCount("createDescriptorSetLayout") - initialLayouts;
    require(acquired > 0 && acquired == layoutCount("destroyDescriptorSetLayout") - initialReleases,
            "Screen features must own and release descriptor layouts");
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 3, "Expected a color grading asset and shaders");
    rhi::NullRhi backend;
    checkBindings(backend, argv[1]);
    checkComposition(backend);
    checkLifecycle(backend, argv[2]);
    const auto stats = backend.allocator().statistics();
    require(!stats.liveImages && !stats.liveBuffers, "View targets leaked");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

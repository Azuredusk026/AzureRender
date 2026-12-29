#include "render/features/screen_effects/DisplayBindings.hpp"
#include "render/features/screen_effects/ScreenComposition.hpp"
#include "render/RenderSettings.hpp"
#include "render/ViewRenderer.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"
#include "render/RenderTargetPool.hpp"
#include "rhi/NullRhi.hpp"

#include <iostream>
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

void checkLifecycle(rhi::NullRhi& backend, const char* shaders) {
    RenderTargetPool targets(backend, backend.allocator(),
        {{48, 32}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM}, 2);
    const auto layout = DisplayBindings::createLayout(backend);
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
    ScreenConfiguration config;
    config.passes = {layout, pass, pass, true, false};
    config.sampler = sampler;
    config.format = VK_FORMAT_R8G8B8A8_UNORM;
    config.extent = context.renderExtent;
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
    const ViewFrameInput input{frame, context, targets, nullptr, nullptr, nullptr, {}, {}, &screen};
    const auto record = [&](bool submit, bool capture) {
        RenderGraph graph;
        renderer.prepareFrame(input);
        const auto calls = backend.calls.size();
        renderer.renderFrame(input, graph);
        const auto& passes = graph.passes();
        require(capture == std::any_of(passes.begin(), passes.end(), [](const auto& p) {
            return p.name == "hold-scene-color"; }), "Unexpected hold history after submission or cancellation");
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        rhi::NullCommandRecorder commands;
        graph.execute(&commands);
        for (auto i = calls; i < backend.calls.size(); ++i)
            require(backend.calls[i].name.find("create") == std::string::npos, "Created a resource during recording");
        if (submit) renderer.submitted(++screen.submitted);
        else renderer.abandoned();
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
    renderer.configure(RendererProfile::named("standard-3d"));
    bool failed = false;
    try { renderer.prepareFrame(input); } catch (const std::exception&) { failed = true; }
    require(failed, "Enabling chromatic must resolve the deliberately missing texture");
    screen.effects.chromatic.reset();
    record(true, false);
    renderer.closeScreen();
    backend.destroyRenderPass(pass);
    backend.destroySampler(sampler);
    backend.destroyDescriptorSetLayout(layout);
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

#include "runtime/GameUi.hpp"
#include "render/Renderer2D.hpp"
#include "rhi/NullRhi.hpp"
#include "assets/Scene2D.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/features/layered2d/Layered2D.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include <iostream>
using namespace azurerender;
static void layeredWorkflow(rhi::NullRhi& backend, const char* shaders) {
    const auto scene = Scene2D::parse(nlohmann::json::parse(R"({
        "schemaVersion":2,"size":[640,360],"effects":{"aperture":6,"focus":0.4},
        "particles":[{"id":"drizzle","kind":"rain","count":73,"depth":0.3},
                     {"id":"dust","kind":"dust","count":3,"depth":0.9}],
        "items":[{"id":"back","kind":"rectangle","rect":[0,0,640,360],"color":"#343957"},
                 {"id":"flag","kind":"rectangle","rect":[30,25,90,140],"sway":4,"depth":0.5}]
    })")).layers();
    RenderSettings settings;
    decodeLevelRenderSettings(settings, {{"layeredLight", 1.25}, {"layeredWeather", 0.25},
                                         {"layeredBlur", 0.5}, {"layeredView", 3}});
    RenderSettings saved;
    decodeLevelRenderSettings(saved, encodeLevelRenderSettings(settings));
    if (saved.layered.light != 1.25F || saved.layered.weather != .25F || saved.layered.blur != .5F ||
        saved.layered.view != 3) throw std::runtime_error("2D draft fields lost in level settings");
    bool failed = false;
    try { decodeLevelRenderSettings(saved, {{"layeredWeather", 3}}); }
    catch (const std::invalid_argument&) { failed = true; }
    if (!failed || saved.layered.weather != .25F) throw std::runtime_error("Invalid 2D scale mutated level");
    RenderContext context;
    context.rhi = &backend;
    context.renderExtent = {640,360};
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.shaderDirectory = shaders;
    auto& allocator = backend.allocator();
    const auto before = allocator.statistics();
    {
        auto output = allocator.createImage2D(640,360,context.sceneColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        const auto view = backend.createImageView(output.image,context.sceneColorFormat,VK_IMAGE_ASPECT_COLOR_BIT,1);
        auto renderer = std::make_unique<Layered2D>(context, scene, std::filesystem::path{});
        const auto run = [&](unsigned slot, unsigned mode, float opacity) {
            RenderGraph graph;
            rhi::ImageBarrierDesc initial{};
            initial.image = output.image;
            const auto color = graph.importImage("scene-color", initial, view);
            const auto start = graph.addPass("scene", []{});
            graph.attachment(start, color, RenderGraphUsage::ColorAttachment, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            context.currentFrame = slot;
            settings.layered.view = mode;
            Layered2DState state;
            state.camera = {18,3};
            state.poses["flag"].opacity = opacity;
            renderer->schedule(graph, {color,0,0,0}, context, settings, state, 1.5F);
            graph.markOutput(color);
            std::string error;
            if (!graph.compile(error)) throw std::runtime_error(error);
            rhi::NullCommandRecorder commands;
            graph.execute(&commands);
            std::vector<std::string> draws;
            for (const auto& call : commands.calls) if (call.name == "draw") draws.push_back(call.detail);
            return draws;
        };
        if (run(0, 0, 1) != std::vector<std::string>{"6","438","7680","18","3"} ||
            run(1, 3, 0) != std::vector<std::string>{"6","3"} || !run(0, 6, 1).empty())
            throw std::runtime_error("Layered rendering, pose visibility or bypass did not reach the recorder");
        renderer.reset();
        backend.destroyImageView(view);
        allocator.destroyImage(output);
    }
    backend.unavailableSampledFormats.insert(VK_FORMAT_R8G8B8A8_SRGB);
    failed = false;
    try { Layered2D unsupported(context, scene, {}); } catch (const std::runtime_error&) { failed = true; }
    backend.unavailableSampledFormats.clear();
    const auto after = allocator.statistics();
    if (!failed || after.liveImages != before.liveImages || after.liveBuffers != before.liveBuffers)
        throw std::runtime_error("2D release or interrupted preparation leaked a GPU resource");
}
int main(int argc,char** argv){if(argc!=4)return 2;try{
    rhi::NullRhi rhi;
    layeredWorkflow(rhi, argv[1]);
    {GameUiRenderer backend(rhi,VK_NULL_HANDLE,argv[1]);
        {GameUi scene(argv[2],argv[3],backend);scene.resize(640,360,1);scene.update(.016);backend.beginFrame(1,{640,360});scene.render();rhi::NullCommandRecorder commands;backend.record(commands);if(!backend.drawCalls())throw std::runtime_error("2D scene and Chinese labels must generate actual render commands");
            const auto label=Renderer2D::projectLabel({0,0,.5F,1},{640,360});if(!label)throw std::runtime_error("World label must project");scene.setText("label",u8"三维对象标签：目标位置");scene.update(.016);backend.beginFrame(2,{640,360});scene.render();backend.record(commands);if(scene.text("label").find(u8"三维对象标签")==std::string::npos||!backend.drawCalls())throw std::runtime_error("World label workflow must share Chinese text rendering");}
        backend.beginFrame(5,{640,360});
    }
    if(rhi.allocator().statistics().liveBuffers||rhi.allocator().statistics().liveImages)throw std::runtime_error("2D scene and font resources must release");
    std::cout<<"2D level, Chinese text, projected world label and resource teardown passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

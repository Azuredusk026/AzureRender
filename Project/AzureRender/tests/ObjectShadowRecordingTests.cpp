#include "scenes/CharacterSceneRenderer.hpp"
#include "render/RenderSettings.hpp"
#include "rhi/NullRhi.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <set>
#include <nlohmann/json.hpp>
#include "render/ObjectShadow.hpp"
using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void verify(const std::filesystem::path& shaders,bool indexed,bool compute,bool exact){
    rhi::NullRhi backend;CharacterSceneRenderer renderer;RenderContext context;
    backend.exactDepthBiasSupported=exact;
    context.rhi=&backend;context.allocator=&backend.allocator();context.shaderDirectory=shaders.string();
    context.renderExtent={256,192};context.bindlessTextures=indexed;context.computeSkinning=compute;context.cullingEnabled=false;
    auto& limits=context.descriptorLimits;
    limits.maxImageDimension2D=4096;limits.maxPerStageResources=4096;
    limits.maxPerStageDescriptorSamplers=limits.maxDescriptorSetSamplers=4096;
    limits.maxPerStageDescriptorSampledImages=limits.maxDescriptorSetSampledImages=4096;
    const auto root=std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR);
    context.rampAtlasPath=(root/"assets_public/toon_ramp_atlas.ppm").string();
    context.scene.resources.push_back({"mesh",(root/"assets_public/scene_inspector/assets/cube.gltf").string()});
    for(unsigned i=0;i<2;++i){
        scene::SceneNodeDesc node;node.id="object-"+std::to_string(i);node.resourceId="mesh";
        node.translation={float(i)*3,0,0};node.scale=i?std::array<float,3>{-2,1,1}:std::array<float,3>{1,1,1};
        node.objectShadow=ecs::ObjectShadowComponent{};node.objectShadow->enabled=false;node.objectShadow->atlasPage=6+i;
        context.scene.nodes.push_back(node);
    }
    RenderSettings settings;settings.faceSdfFeature=false;settings.showcasePlatformFeature=false;settings.silhouetteOutlineEnabled=false;
    context.renderSettings=&settings;
    renderer.onLoad(context);
    require(std::any_of(backend.calls.begin(),backend.calls.end(),[exact](const auto& call){
        return call.name=="createGraphicsPipeline"&&call.detail.find("depthBias=8.000000/0.000000")!=std::string::npos
            &&(call.detail.find("exactDepthBias=1")!=std::string::npos)==exact;
    }),"Object shadows must select exact depth units only on capable backends");
    SceneFrameData frame;frame.renderSettings=&settings;frame.swapchainWidth=256;frame.swapchainHeight=192;
    renderer.updateFrame(frame);const auto before=backend.allocator().statistics().liveImages;
    auto scene=std::make_shared<scene::SceneDescription>(context.scene);
    for(auto& node:scene->nodes)node.objectShadow->enabled=true;
    frame.sceneSnapshot=scene;renderer.updateFrame(frame);
    require(backend.allocator().statistics().liveImages==before+1,"Object atlas must allocate once on first use");
    const auto countAtlasWrites=[&]{return std::count_if(backend.descriptorImageWrites.begin(),backend.descriptorImageWrites.end(),
        [](const auto& write){return write.binding==29;});};
    const auto written=countAtlasWrites();renderer.updateFrame(frame);
    require(countAtlasWrites()==written,"Stable object atlas bindings must avoid per-material descriptor writes each frame");
    RenderGraph graph;SceneGraphResources resources{graph.addResource("color"),graph.addResource("depth"),graph.addResource("normal"),graph.addResource("shadow")};
    renderer.registerPasses(graph,resources,context);std::string error;require(graph.compile(error),error.c_str());
    const auto objectPass=std::find_if(graph.passes().begin(),graph.passes().end(),[](const auto& pass){return pass.name=="object-shadow-atlas";});
    require(objectPass!=graph.passes().end(),"Enabled object components must register their bounded depth producer");
    rhi::NullCommandRecorder recorder;graph.execute(&recorder);
    for(const auto* rect:{"1022x1022@2049,1025","1022x1022@3073,1025"})
        require(std::any_of(recorder.calls.begin(),recorder.calls.end(),[&](const auto& call){return call.name=="setScissor"&&call.detail==rect;}),"Object pages must retain an independent one-texel clear border");
    std::ostringstream enabled;renderer.appendCaptureManifestFields(enabled);
    require(enabled.str().find("\"objectShadowPages\": 2")!=std::string::npos,"Capture state must report both objects");
    auto disabled=std::make_shared<scene::SceneDescription>(*scene);
    for(auto& node:disabled->nodes)node.objectShadow->enabled=false;
    frame.sceneSnapshot=disabled;frame.currentFrame=1;context.currentFrame=1;renderer.updateFrame(frame);
    std::ostringstream off;renderer.appendCaptureManifestFields(off);
    require(off.str().find("\"objectShadowPages\": 0")!=std::string::npos,"Disabling all components must clear the current record count");
    require(backend.allocator().statistics().liveImages==before+1,"Disabled objects retain a reusable atlas without additional allocation");
    rhi::NullCommandRecorder frozen;graph.execute(&frozen);
    require(std::count_if(frozen.calls.begin(),frozen.calls.end(),[](const auto& call){return call.name=="setScissor"&&call.detail=="1022x1022@2049,1025";})==1,
        "Prepared recording must retain its immutable object pages after a different frame update");
    rhi::NullCommandRecorder direct;context.commands=&direct;renderer.recordScene(context);
    require(std::none_of(direct.calls.begin(),direct.calls.end(),[](const auto& call){return call.name=="setScissor"&&call.detail.find("1022x1022")!=std::string::npos;}),
        "Disabled objects must stop their direct-recording draw work");
    renderer.onUnload(context);
    require(!backend.allocator().statistics().liveImages&&!backend.allocator().statistics().liveBuffers,"Object shadows must release all owned resources");
}

void verifyLocalLights(const std::filesystem::path& shaders) {
    rhi::NullRhi backend;
    CharacterSceneRenderer renderer;
    RenderContext context;

    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders.string();
    context.renderExtent = {256, 192};
    // Keep the authored cube centered on the two point lights. The character
    // preview fits the pivot to a bottom vertex of this mesh.
    context.sceneWorldCoordinates = true;
    context.bindlessTextures = false;
    context.computeSkinning = false;
    context.cullingEnabled = false;
    auto& limits = context.descriptorLimits;
    limits.maxImageDimension2D = 4096;
    limits.maxPerStageResources = 4096;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 4096;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 4096;
    const auto root = std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR);
    context.rampAtlasPath = (root / "assets_public/toon_ramp_atlas.ppm").string();
    context.scene.resources.push_back({"mesh", (root / "assets_public/scene_inspector/assets/cube.gltf").string()});

    scene::SceneNodeDesc cube;
    cube.id = "caster";
    cube.resourceId = "mesh";
    context.scene.nodes.push_back(cube);
    for (unsigned i = 0; i < 3; ++i) {
        scene::SceneNodeDesc node;
        node.id = "light" + std::to_string(i);
        node.objectShadow = ecs::ObjectShadowComponent{};
        node.objectShadow->atlasPage = i;
        context.scene.nodes.push_back(node);
        scene::SceneLightDesc light;
        light.id = node.id;
        light.nodeId = node.id;
        light.shape.type = i == 2 ? LightKind::Spot : LightKind::Point;
        light.position = {0, 0, i == 2 ? 3.F : 0.F};
        light.radius = 8.F;
        context.scene.lights.push_back(light);
    }
    RenderSettings settings;
    settings.faceSdfFeature = false;
    settings.showcasePlatformFeature = false;
    settings.sceneLightingEnabled = true;
    context.renderSettings = &settings;
    renderer.onLoad(context);
    SceneFrameData frame;
    frame.renderSettings = &settings;
    frame.swapchainWidth = 256;
    frame.swapchainHeight = 192;
    frame.cameraPosition[2] = 5.F;
    const auto record = [&](unsigned mask, int isolatedFace = -1) {
        auto input = std::make_shared<scene::SceneDescription>(context.scene);
        if (isolatedFace >= 0)
            input->nodes.front().translation[isolatedFace / 2] = (isolatedFace & 1) ? -4.F : 4.F;
        for (unsigned i = 0; i < 3; ++i)
            input->lights[i].enabled = (mask & (1U << i)) != 0;
        frame.sceneSnapshot = input;
        renderer.updateFrame(frame);
        RenderGraph graph;
        SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                      graph.addResource("normal"), graph.addResource("shadow")};
        renderer.registerPasses(graph, resources, context);
        std::string error;
        require(graph.compile(error), error.c_str());
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
        std::set<std::string> expected;
        for (unsigned page = 0; page < 2; ++page)
            if (mask & (1U << page)) {
                constexpr auto side = kObjectShadowTileSize / 3;
                for (int f = 0; f < 6; ++f) {
                    if (isolatedFace >= 0 && f != isolatedFace) continue;
                    expected.insert(std::to_string(side - 2) + "x" + std::to_string(side - 2) + "@" +
                                    std::to_string(page * kObjectShadowTileSize + (f % 3) * side + 1) + "," +
                                    std::to_string((f / 3) * side + 1));
                }
            }
        if (mask & 4U) expected.insert("1022x1022@2049,1");
        std::set<std::string> actual;
        for (const auto& call : recorder.calls)
            if (call.name == "setScissor" &&
                (call.detail.find("339x339@") == 0 || call.detail.find("1022x1022@") == 0))
                require(actual.insert(call.detail).second, "Shadow face duplicated");
        if (actual != expected) {
            std::ostringstream message;
            message << "Local shadow tile mismatch for mask " << mask;
            for (const auto& tile : expected)
                if (!actual.count(tile)) message << " missing " << tile;
            for (const auto& tile : actual)
                if (!expected.count(tile)) message << " unexpected " << tile;
            std::ostringstream fields;
            renderer.appendCaptureManifestFields(fields);
            const auto json = fields.str();
            const auto begin = json.find("\"objectShadowPages\"");
            if (begin != std::string::npos) message << " " << json.substr(begin, json.find('\n', begin) - begin);
            throw std::runtime_error(message.str());
        }
    };
    for (int f = 0; f < 6; ++f) {
        record(1U, f);
        renderer.onFrameAbandoned();
    }
    record(5U);
    renderer.onFrameAbandoned();
    unsigned frameId = 0;
    for (unsigned mask : {3U, 7U, 5U, 0U, 2U, 3U}) {
        settings.shadow.filter = mask == 5 ? MainLightShadowFilter::Nearest : MainLightShadowFilter::Tent7;
        record(mask);
        renderer.onFrameSubmitted(++frameId);
    }
    std::ostringstream output;
    renderer.appendCaptureManifestFields(output);
    const auto capture = output.str();
    const auto start = capture.find("\"shadowSubmissions\"");
    require(start != std::string::npos, "Missing submitted shadow views");
    const auto left = capture.find('{', start);
    const auto end = capture.find(",\n", left);
    const auto report = nlohmann::json::parse(capture.substr(left, end - left));
    const auto& runs = report.at("runs");
    require(report.at("overflowFrames") == 0 && runs.size() == 6 && runs[0].at("frames") == 1 &&
                runs[0].at("lights").size() == 2 && runs[1].at("lights").size() == 3 &&
                runs[1].at("lights")[2].at("views") == 1 && runs[2].at("filter") == 1 &&
                runs[3].at("lights").empty() && runs[4].at("lights")[0].at("id") == "light1" &&
                runs[4].at("lights")[0].at("views") == 6 && runs[5].at("filter") == 5,
            "Shadow report must follow submitted pages, not abandoned recordings");
    renderer.onUnload(context);
    require(!backend.allocator().statistics().liveImages && !backend.allocator().statistics().liveBuffers,
            "Local light atlases did not retire");
}

void verifyShadowOnlySkinning(const std::filesystem::path& shaders) {
    rhi::NullRhi backend;
    CharacterSceneRenderer renderer;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders.string();
    context.renderExtent = {256, 192};
    context.computeSkinning = true;
    context.cullingEnabled = true;
    auto& limits = context.descriptorLimits;
    limits.maxImageDimension2D = 4096;
    limits.maxPerStageResources = 4096;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 4096;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 4096;
    const auto root = std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR);
    context.rampAtlasPath = (root / "assets_public/toon_ramp_atlas.ppm").string();
    context.scene.resources.push_back({"rig", (root / "examples/npr-room/assets/room-character.gltf").string()});
    scene::SceneNodeDesc node;
    node.id = node.resourceId = "rig";
    node.objectShadow = ecs::ObjectShadowComponent{};
    context.scene.nodes.push_back(node);

    RenderSettings settings;
    settings.faceSdfFeature = false;
    settings.showcasePlatformFeature = false;
    settings.silhouetteOutlineEnabled = false;
    settings.shadowDistance = 20;
    context.renderSettings = &settings;
    renderer.onLoad(context);

    SceneFrameData frame;
    frame.renderSettings = &settings;
    frame.swapchainWidth = 256;
    frame.swapchainHeight = 192;
    frame.cameraPosition[2] = 8;
    const auto record = [&](float x, bool objectShadow) {
        auto scene = std::make_shared<scene::SceneDescription>(context.scene);
        scene->nodes.front().translation[0] = x;
        scene->nodes.front().objectShadow->enabled = objectShadow;
        frame.sceneSnapshot = scene;
        renderer.updateFrame(frame);
        RenderGraph graph;
        SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                      graph.addResource("normal"), graph.addResource("shadow")};
        renderer.registerPasses(graph, resources, context);
        std::string error;
        require(graph.compile(error), error.c_str());
        return graph;
    };
    const auto countCommands = [](const RenderGraph& graph, const char* passName, const char* command) {
        const auto& passes = graph.passes();
        const auto pass = std::find_if(passes.begin(), passes.end(),
                                      [passName](const auto& item) { return item.name == passName; });
        if (pass == passes.end())
            return std::ptrdiff_t{0};
        rhi::NullCommandRecorder recorder;
        pass->recordCommands(recorder);
        return std::count_if(recorder.calls.begin(), recorder.calls.end(),
                             [command](const auto& call) { return call.name == command; });
    };

    auto visible = record(0.F, true);
    require(countCommands(visible, "character-main", "drawIndexed") > 0 &&
            countCommands(visible, "object-shadow-atlas", "drawIndexed") > 0 &&
            countCommands(visible, "character-skinning", "dispatch") == 1,
            "The main view and object atlas must share one skinning dispatch for a visible rig");
    auto shadowOnly = record(10000.F, true);
    require(countCommands(shadowOnly, "character-main", "drawIndexed") == 0 &&
            countCommands(shadowOnly, "character-shadow", "drawIndexed") == 0 &&
            countCommands(shadowOnly, "object-shadow-atlas", "drawIndexed") > 0,
            "The offscreen rig must draw exclusively into the object shadow atlas");
    require(countCommands(shadowOnly, "character-skinning", "dispatch") == 1,
            "The object shadow atlas requires current skinning for the offscreen rig");
    auto culled = record(10000.F, false);
    require(countCommands(culled, "object-shadow-atlas", "drawIndexed") == 0 &&
            countCommands(culled, "character-skinning", "dispatch") == 0,
            "An offscreen rig with no shadow consumers must remain culled");

    renderer.onUnload(context);
    require(!backend.allocator().statistics().liveImages && !backend.allocator().statistics().liveBuffers,
            "The skinned object shadow fixture must release all owned resources");
}
}
int main(int argc,char** argv)try{
    require(argc==2,"Expected shader directory");
    verifyLocalLights(argv[1]);
    verifyShadowOnlySkinning(argv[1]);
    for(bool exact:{false,true})for(bool indexed:{false,true})for(bool compute:{false,true})verify(argv[1],indexed,compute,exact);
    std::cout<<"Object shadow recording: lazy allocation, two mirrored/scaled instances, immutable graph, disable and release passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}

#include "assets/Scene2D.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/BloomPyramid.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "render/features/layered2d/Layered2D.hpp"
#include "render/features/layered2d/Layered2DPost.hpp"
#include "runtime/Layered2DCommands.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <cmath>
#include <iostream>

namespace {
using namespace azurerender;
using Signal = std::vector<float>;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

double difference(const Signal& a, const Signal& b) {
    double total = 0;
    for (std::size_t i = 0; i < a.size(); ++i) total += std::abs(a[i] - b.at(i));
    return total / a.size();
}

void verify(test::VulkanComputeFixture& gpu, char** argv, VkExtent2D size) {
    auto& rhi = *gpu.backend;
    RenderContext context;
    context.rhi = &rhi;
    context.allocator = &gpu.allocator;
    context.renderExtent = size;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.shaderDirectory = argv[1];
    std::unique_ptr<FeatureTexture> target;
    FeatureTextureBatch batch(rhi);
    batch.add(target, VK_IMAGE_VIEW_TYPE_2D, {size.width,size.height,1}, context.sceneColorFormat, 1, 1,
              {textureUse::copyDestination, textureUse::colorWrite | textureUse::computeRead});
    batch.commit();
    const auto scene = Scene2D::parse(nlohmann::json::parse(R"({
        "schemaVersion":2, "size":[96,54], "ambient":[0.15,0.12,0.17], "rules":["stone-orm.png"],
        "lights":[{"kind":"point","vector":[24,26,30],"range":87,"color":[1,0.6,0.3],"intensity":5},
                  {"kind":"directional","vector":[1,-1,0.7],"color":[0.5,0.8,1]}],
        "effects":{"focus":0.25,"aperture":10},
        "items":[{"id":"surface","kind":"sprite","rect":[-6,-6,108,66],"depth":0.25,
                  "image":"stone-albedo.png","normal":"stone-normal.png","mask":"stone-orm.png",
                  "rim":0.6,"emission":4,"variants":["stone-orm.png"]},
                 {"id":"edge","kind":"rectangle","rect":[58,0,8,54],"depth":0.9,"sway":6,"color":"#2684ac80"}]
    })")).layers();
    const auto assets = std::filesystem::u8path(argv[2]);
    auto renderer = std::make_unique<Layered2D>(context, scene, assets);
    BloomPyramid bloom(rhi, size, 1, 1 << 20, {target->view()},
                       readBinaryFile(context.shaderDirectory + "/bloom_downsample.comp.spv"));
    FeatureBindings bindings(rhi, {{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},
                                   {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}}, 2, {});
    FeatureComputeKernel probe(rhi, argv[3], bindings.layout(), 1);
    const auto bytes = VkDeviceSize(size.width) * size.height * 4 * sizeof(float);
    FeatureBuffer out(gpu.allocator, bytes, true);
    for (unsigned i = 0; i < 2; ++i) {
        bindings.image(i, 0, i ? bloom.view(0) : target->view(), bloom.sampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        bindings.buffer(i, 1, out.value());
    }
    unsigned frame = 0;
    const VkClearColorValue background{{.25F, .5F, .75F, 1.F}};
    auto read = [&](const Layered2DState& state, unsigned mode = 0, bool bright = false, float seconds = 1.5F,
                    bool colored = false) {
        RenderGraph graph;
        const auto color = target->import(graph, "scene-color").resource;
        const auto clear = graph.addCommandPass("clear", [&](auto& cmd) {
            cmd.clearColorImage(target->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                colored ? background : VkClearColorValue{});
        });
        graph.use(clear, color, RenderGraphUsage::TransferDst, true);
        context.currentFrame = frame++ % 2;
        RenderSettings settings;
        settings.layered.view = mode;
        applyLayered2DPost(state, settings);
        renderer->schedule(graph, {color,0,0,0}, context, settings, state, seconds);
        const auto input = bright ? bloom.schedule(graph, 0, color, settings.bloom.threshold,
                                                    settings.bloom.softKnee).images[0] : color;
        const auto extent = bright ? bloom.layout().base : size;
        const auto& buffer = out.value();
        const auto copy = graph.addCommandPass("probe", [&](auto& cmd) {
            probe.dispatchNoPush(cmd, 0, bindings.set(bright ? 1 : 0), (extent.width+7)/8, (extent.height+7)/8);
            cmd.bufferBarrier({buffer.buffer,0,buffer.size,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                               VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT});
        });
        graph.use(copy, input, RenderGraphUsage::ComputeSampled, false);
        graph.markSideEffect(copy);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        gpu.submit([&](auto& cmd, VkCommandBuffer) { graph.execute(&cmd); });
        gpu.allocator.invalidate(buffer,0,buffer.size);
        auto* samples = static_cast<const float*>(buffer.mapped);
        Signal values(samples, samples + extent.width * extent.height * 4);
        for (const auto v : values) require(std::isfinite(v), "Non-finite layer output");
        return values;
    };
    const auto lit = read({});
    {
        auto relit = std::make_shared<Layered2DScene>(*scene);
        relit->lights.front().intensity = 0;
        relit->ambient = {.04F, .06F, .08F};
        auto incompatible = std::make_shared<Layered2DScene>(*scene);
        incompatible->items.front().normal = "stone-orm.png";
        const auto before = gpu.allocator.statistics();
        require(!renderer->updateParameters({}, relit) && !renderer->updateParameters(scene, {}) &&
                !renderer->updateParameters(relit, scene) && !renderer->updateParameters(scene, incompatible) &&
                renderer->matches(scene) && lit == read({}), "A stale or incompatible reload changed the frame");
        require(renderer->updateParameters(scene, relit) && renderer->matches(relit), "Compatible light edit");
        const auto delta = difference(lit, read({}));
        require(delta > .01 && renderer->updateParameters(relit, scene) && lit == read({}),
                "A light update did not affect the GPU sample or failed to recover it");
        const auto after = gpu.allocator.statistics();
        require(before.imageAllocations == after.imageAllocations && before.bufferAllocations == after.bufferAllocations,
                "Lighting reload allocated GPU resources");
        std::cout << "Light update delta=" << delta << " restore=exact buffersAdded=0 imagesAdded=0\n";
    }
    const auto mask = read({},4);
    const auto normal = read({},3);
    require(mask[0] > .99F && mask[2] < .01F && normal[2] > .95F, "Mask or normal texture was not bound");
    require(difference(lit,read({},2)) > .01, "Lighting has no effect");
    require(difference(lit,read({})) == 0, "Debug view persisted on the following frame");
    require(difference(lit,read({},0,false,2.F)) > .00001, "Sway mesh failed to move");
    Layered2DState state;
    applyLayered2DCommands(*scene, state, nlohmann::json::array(
        {{"time", 1.5}, {"lensWeatherFirst", true}, {"layeredWeather", 0}}));
    require(difference(lit, read(state,0,false,4.F)) == 0, "A frozen layer sample followed the frame clock");
    RenderSettings post;
    applyLayered2DPost(state, post);
    require(post.lens.weatherFirst && post.layered.weather == 0, "Post settings lost a discrete or zero value");
    applyLayered2DCommands(*scene, state, {{"motion", "edge", 0, 0}, {"lensWeatherFirst", false}});
    applyLayered2DPost(state, post);
    require(!post.lens.weatherFirst && difference(lit, read(state)) > .00001, "Motion or lens order ignored");
    applyLayered2DCommands(*scene, state, {{"reset"}, {"projection", 18, 2, .25}});
    require(difference(lit, read(state)) > .001, "Depth-relative projection did not shift the near plane");
    applyLayered2DCommands(*scene, state, {{"reset"}, {"lightColor", 0, 0, 0, 0, 0}});
    require(difference(lit, read(state)) > .005, "Light color did not reach the GPU");
    applyLayered2DCommands(*scene, state, {{"reset"}, {"ambient", 1, 1, 1}, {"temperature", 1800}});
    require(difference(lit, read(state)) > .01, "Ambient override did not reach the material");
    applyLayered2DCommands(*scene, state, {{"reset"}, {"layeredLight", 0}});
    require(read(state)[0] == 0, "Zero lighting multiplier was not applied");
    applyLayered2DCommands(*scene, state, {{"reset"}, {"aperture", 0}, {"focus", 1}, {"motion","edge",0,0}});
    const auto pinhole = read(state);
    applyLayered2DCommands(*scene, state, nlohmann::json::array({{"aperture", 10}, {"layeredBlur", 0}}));
    require(difference(pinhole, read(state)) == 0, "Blur bypass changed the pinhole image");
    applyLayered2DCommands(*scene, state, nlohmann::json::array({{"layeredBlur", 1}}));
    require(difference(pinhole, read(state)) > .00001, "Aperture did not change the image");
    for (const auto& bad : {nlohmann::json::array({"time", -1}), nlohmann::json::array({"projection",1,1,2}),
            nlohmann::json::array({"lightColor",2,1,1,1,1}), nlohmann::json::array({"motion","missing",1,1}),
            nlohmann::json::array({"lensWeatherFirst",1}), nlohmann::json::array({"temperature", 0})}) {
        bool rejected = false;
        try { applyLayered2DCommands(*scene, state, nlohmann::json::array({{"reset"}, bad})); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected && state.focus == 1.F, "Invalid batch committed a partial reset");
    }
    applyLayered2DCommands(*scene, state, nlohmann::json::array({{"reset"}}));
    require(difference(lit, read(state)) == 0, "Authored overrides survived a reset");
    state.poses["surface"].opacity = .5F;
    state.poses["edge"].opacity = 0.F;
    const auto overlay = read(state,0,false,1.5F,true);
    const auto untouched = read(state,6,false,1.5F,true);
    for (std::size_t i = 0; i < overlay.size(); ++i) {
        require(untouched[i] == background.float32[i % 4], "Bypass changed the non-black scene");
        // The left third contains only the opaque source sprite before applying the pose.
        if ((i / 4) % size.width < size.width / 3)
            require(std::abs(overlay[i] - .5F * (lit[i] + untouched[i])) < .002F,
                    "Color LOAD or premultiplied alpha composition damaged the scene");
    }
    state = {};
    state.lightScale = 0.F;
    const auto dark = read(state);
    require(dark[0] == 0 && dark[1] == 0 && dark[2] == 0, "Blue mask channel failed to suppress emission");
    // The whole aperture is inside this opaque sprite. Magnification selects
    // the weighted 3x3 path, including subpixel taps that round down in FP16.
    state.poses["edge"].opacity = 0.F;
    state.poses["surface"].scale = 9.25F;
    state.aperture = 2.8F;
    state.focus = .75F;
    const auto opaque = read(state);
    require(opaque == read(state, 0, false, 1.5F, true),
            "Defocused opaque texels leaked the scene behind the layer");
    state = {};
    state.lightVectors[0] = {78,26,30};
    require(difference(lit,read(state)) > .01, "Point light failed to move");
    state = {};
    state.camera = {14,0};
    require(difference(lit,read(state)) > .005, "Parallax did not move the layers");
    state = {};
    state.focus = 1.F;
    const auto defocus = difference(lit,read(state));
    state = {};
    state.rain = 1.F;
    const auto wet = read(state);
    const auto rain = difference(lit,wet);
    state.poses["edge"].opacity = 0.F;
    const auto paused = read(state);
    require(difference(paused,read(state)) == 0 && difference(paused,read(state,0,false,2.F)) > .0001,
            "Paused time changed across slots or advancing time did not animate rain");
    state.poses.clear();
    require(defocus > .00001 && rain > .0001 && difference(lit,read(state,1)) == 0, "Defocus, rain or bypass failed");
    applyLayered2DCommands(*scene,state,{{"reset"},{"camera",6,0},{"pose","surface",0,0,1,1,1}});
    require(difference(lit,read(state)) > .04, "Variant failed");
    {
        using Json = nlohmann::json;
        const auto after = read(state);
        const auto origin = Json::array({{"reset"}, {"time", 1.5}});
        auto sample = [&](const char* mode, double progress, const char* rule = "", double amount = 1.) {
            auto next = state;
            applyLayered2DCommands(*scene, next, Json::array({
                Json::array({"transition", mode, progress, amount, .03, rule, origin})}));
            return read(next);
        };
        for (const auto& name : Layered2DTransition::names) {
            auto rule = name == "wipe" ? "stone-orm.png" : "";
            require(difference(sample(name.data(), 0, rule), lit) < .00002 &&
                    difference(sample(name.data(), 1, rule), after) < .00002,
                    "Transition endpoints changed the source or destination");
        }
        const auto dissolve = sample("dissolve", .5);
        const auto dark = sample("black", .5);
        const auto flash = sample("white", .5);
        for (std::size_t i = 0; i < dissolve.size(); ++i) {
            const float average = (lit[i] + after[i]) * .5F;
            require(std::abs(dissolve[i] - average) < .002F + .002F * average, "HDR midpoint is not a cross dissolve");
            require(dark[i] == (i%4 == 3 ? 1.F : 0.F) && flash[i] == (i%4 == 3 ? 1.F : 8.F),
                    "Black or white midpoint did not cover the whole screen");
        }
        require(difference(sample("chromatic", .5), dissolve) > .0001, "RGB displacement missing");
        require(difference(sample("chromatic", .5, "", 0), dissolve) < .00002, "Zero dispersion changed the plate");
        require(difference(sample("wipe", .5, "stone-orm.png"), dissolve) > .002, "Rule sampler was ignored");
        require(difference(sample("blur", .5), dissolve) > .0001, "Transition blur missing");
        require(difference(sample("dissolve", .5), dissolve) == 0, "Seeking reused the previous flight's plate");
        for (const auto& bad : {Json::array({"transition", "wipe", .4, 1, .1, "missing", origin}),
                 Json::array({"transition", "unknown", .4, 1, .1, "", origin}),
                 Json::array({"transition", "black", 1.1, 1, .1, "", origin}),
                 Json::array({"transition", "black", .2, 1, .1, "", Json::array({{"reset"}, {"transition"}})})}) {
            bool rejected = false;
            try { applyLayered2DCommands(*scene, state, Json::array({{"reset"}, bad})); }
            catch (const std::invalid_argument&) { rejected = true; }
            require(rejected && state.camera[0] == 6 && !state.transition, "Invalid transition changed the live plate");
        }
    }
    state.post.bloomThreshold = .05F;
    const auto bright = read(state,0,true);
    state.post.bloomThreshold = 8.F;
    require(difference(bright,read(state,0,true)) > .01, "Bloom ignored layered radiance or threshold");
    state.post.bloomThreshold = .55F;
    const auto hard = read(state,0,true);
    state.post.bloomSoftKnee = 1.F;
    const auto knee = difference(hard,read(state,0,true));
    require(knee > .0001, "Bloom soft knee did not affect layered HDR");
    const auto off = read(state,6);
    for (float v : off) require(v == 0, "Layer bypass modified scene color");
    require(difference(lit,read({})) == 0, "Bypass did not recover the base layer state");

    // Isolate mesh motion from lighting, particle shading and post processing.
    const auto mesh = Scene2D::parse(nlohmann::json::parse(R"({
        "schemaVersion":2,"size":[96,54],"items":[
          {"id":"tile","kind":"sprite","rect":[6,3,84,48],"image":"stone-albedo.png"}]
    })")).layers();
    renderer = std::make_unique<Layered2D>(context, mesh, assets);
    const auto rigidTile = read({});
    for (const auto& control : {nlohmann::json::array({"motion", "tile", 0, 5}),
             nlohmann::json::array({"deform", "tile", 7, 0, 1, .05}),
             nlohmann::json::array({"deform", "tile", 0, 3, 1.4, -.2})}) {
        Layered2DState deform;
        applyLayered2DCommands(*mesh, deform, nlohmann::json::array({control}));
        const auto a = read(deform);
        require(difference(a, rigidTile) > .0001, "No vertex displacement in one deformation channel");
        require(difference(a, read(deform, 0, false, .3F)) > .0001, "Frozen deformation");
        require(difference(a, read(deform)) == 0, "Mesh seek drift");
        deform.meshEnabled = false;
        require(difference(rigidTile, read(deform)) == 0, "Disabled mesh changed a pixel");
    }
    // Compare the same emitter at the same time, moving only its sort key.
    // The blocker must be pixel-identical to the empty view only in the rear case.
    auto layered = Scene2D::parse(nlohmann::json::parse(R"({
        "schemaVersion":2,"size":[96,54],"items":[
          {"id":"sky","kind":"rectangle","color":"#0c1830","depth":0.1,"rect":[-1,-1,98,56]},
          {"id":"actor","kind":"rectangle","color":"#602128","depth":0.6,"rect":[32,0,32,54]}],
        "particles":[
          {"id":"rain","kind":"rain","depth":0.4,"parallax":0.4,"count":221,"wind":-35,"size":4,"seed":15,"color":"#bddfff00"},
          {"id":"dust","kind":"dust","depth":0.4,"parallax":0.4,"count":135,"size":2,"seed":99,"color":"#ffdd8800"},
          {"id":"leaves","kind":"leaves","depth":0.4,"parallax":0.4,"count":78,"size":3,"seed":45,"color":"#ff997700"}]
    })")).layers();
    renderer = std::make_unique<Layered2D>(context, layered, assets);
    const auto empty = read({});
    auto regionDelta = [&](const Signal& a, const Signal& b, bool actor) {
        unsigned changed = 0;
        for (unsigned y = 0; y < size.height; ++y) {
            for (unsigned x = 0; x < size.width; ++x) {
                const float u = (x + .5F) / size.width;
                if (actor ? (u < .36F || u > .64F) : (u > .3F && u < .7F)) continue;
                const auto i = 4 * (y * size.width + x);
                if (a[i] != b[i] || a[i+1] != b[i+1] || a[i+2] != b[i+2]) ++changed;
            }
        }
        return changed;
    };
    std::vector<Signal> rear;
    for (const auto& item : layered->particles) {
        Layered2DState live;
        applyLayered2DCommands(*layered, live, nlohmann::json::array({{"particle", item.id, .8}}));
        const auto a = read(live);
        const auto outside = regionDelta(empty, a, false);
        require(outside > 48 && !regionDelta(empty, a, true), "Particles missing or drawn on top of actor");
        require(difference(a, read(live, 0, false, .25F)) > .0001, "Particles did not animate");
        require(difference(a, read(live)) == 0, "Particle seek drift");
        require(a == read(live, 0, false, 1.5F, true), "Particle coverage exposed an opaque backdrop");
        live.particlesEnabled = false;
        require(difference(empty, read(live)) == 0, "Disabled particles still visible");
        rear.push_back(a);
    }
    Layered2DState both;
    applyLayered2DCommands(*layered, both, nlohmann::json::parse(R"([
        ["reset"], ["time",0.2], ["particle","rain",1],
        ["transition","dissolve",0.5,1,0.1,"",[["reset"],["time",1.5],["particle","dust",0.8]]]
    ])"));
    const auto composite = read(both);
    require(composite == read(both, 0, false, 1.5F, true), "Opaque transition exposed the 3D scene");
    both.transition.reset();
    const auto next = read(both);
    for (std::size_t i = 0; i < next.size(); ++i)
        require(std::abs(composite[i] - .5F * (next[i] + rear[1][i])) < .003F, "Plate particle data aliased");
    auto front = std::make_shared<Layered2DScene>(*layered);
    for (auto& item : front->particles) item.depth = .7F;
    auto oversized = std::make_shared<Layered2DScene>(*layered);
    ++oversized->particles.front().count;
    const auto beforeDepth = gpu.allocator.statistics();
    require(!renderer->updateParameters(layered, oversized) && renderer->matches(layered) && next == read(both),
            "Particle capacity changed without a resource rebuild");
    require(renderer->updateParameters(layered, front), "Cannot update emitter depth");
    const auto movedForward = read(both);
    unsigned n = 0;
    for (const auto& item : front->particles) {
        Layered2DState live;
        live.particleOpacity[item.id] = .8F;
        const auto a = read(live);
        const auto inside = regionDelta(empty, a, true);
        require(inside > 24 && !regionDelta(a, rear[n], false), "Depth failed to move identical emitter forward");
        std::cout << item.id << " rearInside=0 rearOutside=" << regionDelta(rear[n++], empty, false)
                  << " frontInside=" << inside << '\n';
    }
    require(renderer->updateParameters(front, layered) && next == read(both), "Particle depth restoration drifted");
    const auto afterDepth = gpu.allocator.statistics();
    require(beforeDepth.imageAllocations == afterDepth.imageAllocations &&
            beforeDepth.bufferAllocations == afterDepth.bufferAllocations, "Depth update allocated GPU resources");
    renderer = std::make_unique<Layered2D>(context, front, assets);
    require(movedForward == read(both), "A live depth update disagrees with a new renderer");
    std::cout << "Particle update fresh=exact restore=exact buffersAdded=0 imagesAdded=0\n";
    for (const auto& bad : {nlohmann::json::array({"deform","sky",1,0,-1,0}),
             nlohmann::json::array({"deform","absent",0,0,1,0}),
             nlohmann::json::array({"particle","absent",.7}), nlohmann::json::array({"particle","dust",2})}) {
        bool rejected = false;
        try { applyLayered2DCommands(*front, both, nlohmann::json::array({{"reset"}, bad})); }
        catch (const std::exception&) { rejected = true; }
        require(rejected && both.particleOpacity.at("rain") == 1, "Invalid controls changed the particle frame");
    }

    // A fully covered opaque pixel keeps its FP16 value at every aperture.
    // Include long horizontal and vertical plates with non-binary radii.
    for (const auto& spec : {std::array<float, 3>{736,230,.24F}, {736,46,.30F}, {16,380,.9F}}) {
        const auto [width, height, depth] = spec;
        auto plate = std::make_shared<Layered2DScene>();
        plate->size = scene->size;
        plate->focus = .55F;
        auto& item = plate->items.emplace_back();
        item.id = "opaque";
        item.depth = depth;
        item.rect = {(plate->size[0]-width)*.5F, (plate->size[1]-height)*.5F, width, height};
        item.tint = {1.F,.5F,.25F,1.F};
        renderer = std::make_unique<Layered2D>(context, plate, assets);
        const auto center = 4 * ((size.height / 2) * size.width + size.width / 2);
        const auto reference = read({},2);
        require(reference[center] == 1.F && reference[center+3] == 1.F, "Missing opaque tile");
        for (const float aperture : {2.8F,3.1F,4.7F,5.5F,6.2F,7.9F,9.3F,11.6F,13.4F,16.5F}) {
            Layered2DState test;
            test.aperture = aperture;
            for (bool colored : {false,true}) {
                const auto values = read(test,2,false,1.5F,colored);
                for (unsigned channel = 0; channel < 4; ++channel) {
                    require(values[center+channel] == reference[center+channel],
                            "An unclipped aperture changed an opaque pixel");
                }
            }
        }
    }

    // The existing 2x2 fixture has contrasting columns and B = A = 128.
    auto optics = std::make_shared<Layered2DScene>();
    optics->size = scene->size;
    optics->focus = 0;
    optics->aperture = 8;
    auto& tile = optics->items.emplace_back();
    tile.id = "tile";
    tile.image = tile.normal = tile.mask = "fixture_hair_data.png";
    tile.rect = {32,7,32,40};
    const auto publicAssets = assets.parent_path().parent_path().parent_path();
    renderer = std::make_unique<Layered2D>(context, optics, publicAssets / "third_person");
    constexpr float tileAlpha = 128.F / 255.F;
    const float density = std::fmax(size.width / optics->size[0], size.height / optics->size[1]);
    const auto column = [&](float x) { return static_cast<unsigned>(size.width * .5F + x * density); };
    const auto row = (size.height / 2) * size.width;
    // Probe the color transition inside the full aperture, then its clipped left edge.
    const auto detail = 4 * (row + column(-7.5F));
    const auto edgeX = column(-12.F);
    const auto contour = 4 * (row + edgeX);
    const float inset = .5F * tile.rect[2] + (edgeX + .5F - size.width * .5F) / density;
    state = {};
    const auto sharp = read(state,2);
    state.focus = .25F / optics->aperture;
    require(difference(sharp,read(state,2)) == 0, "Near focus distorted the sprite");
    state.zoom = .04F;
    state.focus = 5.F / optics->aperture; // Less than 0.35 screen pixels at either extent.
    const auto reduced = read(state,2);
    require(std::abs(reduced[4 * (row + size.width / 2) + 3] - tileAlpha) < .003F,
            "Subpixel defocus eroded a minified sprite");
    state.zoom = 1.F;
    state.focus = 1.F;
    for (unsigned view : {3u,4u}) {
        const auto focused = read({},view);
        require(read(state,view)[detail] > focused[detail] + .006F, "Defocus left normal or mask detail sharp");
    }
    // Inverse zoom keeps the projected quad fixed while its canvas size changes.
    for (float scale : {.5F,1.F,2.F}) {
        state.poses["tile"].scale = scale;
        state.zoom = 1.F / scale;
        const auto blurred = read(state,2);
        const float a = blurred[contour + 3];
        const float coverage = std::fmin(1.F, .5F + inset * scale / (2.F * optics->aperture));
        require(std::abs(a - tileAlpha * coverage) < .003F, "Defocus repeated edges or used the wrong units");
        require(sharp[contour + 2] > .1F && std::abs(blurred[contour + 2] - sharp[contour + 2] * coverage) < .002F,
                "Defocus darkened premultiplied blue");
        if (scale == 1.F) {
            require(blurred[detail] > sharp[detail] + .012F, "Defocus left albedo detail sharp");
            const auto over = read(state,2,false,1.5F,true);
            const float expected = blurred[contour + 2] + background.float32[2] * (1.F - a);
            require(std::abs(over[contour + 2] - expected) < .002F,
                    "Defocused silhouette did not preserve the background");
        }
    }

    // Probe the final lit image on an opaque white tile. The two data texels
    // have R = 192 and 255. Only the mask can darken one side under flat light.
    auto receiver = std::make_shared<Layered2DScene>(*optics);
    receiver->ambient = {};
    receiver->lights.push_back({{0,0,1}, {1,1,1}});
    receiver->items.front().image.clear();
    receiver->items.front().normal.clear();
    renderer = std::make_unique<Layered2D>(context, receiver, publicAssets / "third_person");
    const auto left = 4 * (row + column(-12.F));
    const auto right = 4 * (row + column(12.F));
    const auto flat = read({});
    require(std::abs(flat[left] - 192.F / 255.F) < .003F && std::abs(flat[right] - 1.F) < .003F,
            "Direct lighting ignored the red channel of the mask");
    auto relief = std::make_shared<Layered2DScene>(*receiver);
    relief->items.front().normal = tile.normal;
    renderer = std::make_unique<Layered2D>(context, relief, publicAssets / "third_person");
    const auto grazing = read({});
    require(grazing[left] < .01F && grazing[right] < .01F, "Normal map did not turn the surface away from the light");
    state = {};
    applyLayered2DCommands(*relief, state, {{"light", 0, 1, 0, 0}});
    const auto side = read(state);
    require(side[left] > .30F && side[left] < .40F && side[right] > .85F,
            "Moving the light did not reveal both masked normals");
    applyLayered2DCommands(*relief, state, {{"light", 0, 0, 1, 0}});
    const auto back = read(state);
    require(back[left] == 0 && back[right] == 0, "Normal Y was not converted to canvas coordinates");

    auto stress = std::make_shared<Layered2DScene>(*scene);
    stress->items.resize(1);
    stress->items[0].normal = "stone-orm.png"; // Tangent-facing vectors for a strong rim.
    stress->items[0].mask.clear();
    stress->items[0].rim = 8;
    stress->lights.assign(8, Layered2DScene::Light{{1,-.6F,0},{8,8,8},0,32});
    renderer = std::make_unique<Layered2D>(context, stress, assets);
    state = {};
    state.lightScale = 8;
    const auto extreme = read(state);
    require(extreme.front() > 10000.F && extreme.front() <= 64000.F, "HDR layer light bounds failed");
    std::cout << size.width << "x" << size.height << " defocus=" << defocus << " rain=" << rain
              << " softKnee=" << knee << '\n';
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 4, "Expected shader directory, material directory and probe");
    azurerender::test::VulkanComputeFixture gpu(true);
    for (auto size : {VkExtent2D{96,54}, VkExtent2D{151,85}}) {
        verify(gpu,argv,size);
        const auto stats = gpu.allocator.statistics();
        require(!gpu.errors && !stats.liveBuffers && !stats.liveImages, "Validation or view teardown failed");
    }
    std::cout << "Layered 2D Vulkan validation=0 resources=0\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

#include "extensions/RenderPipeline.hpp"
#include "extensions/IStudioLightReceiver.hpp"
#include "render/EnvironmentAsset.hpp"
#include "render/RenderViewService.hpp"
#include "render/features/EnvironmentLighting.hpp"
#include "render/features/volumetric_clouds/VolumetricCloudsFeature.hpp"
#include "scene/WaterMediumComponent.hpp"
#include "rhi/NullRhi.hpp"
#include "runtime/SceneDocument.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/EnvironmentComponents.hpp"
#include "scene/SceneDescription.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include <chrono>
#include "scenes/BuiltinRendererCatalog.hpp"
#include "scenes/SampleSceneRenderer.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace azurerender;

namespace {
using Events = std::vector<std::string>;
constexpr RenderGraphKey<RenderGraph::ResourceId> sceneColorKey{"test.scene-color"};

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class Action>
void rejected(Action action, std::string_view diagnostic) {
    try {
        action();
    } catch (const std::exception& error) {
        require(std::string_view(error.what()).find(diagnostic) != std::string_view::npos,
                "Unexpected failure diagnostic");
        return;
    }
    throw std::runtime_error("Expected rejection");
}

class Legacy : public ISceneRenderer {
public:
    explicit Legacy(Events& events) : events_(events) {}
    std::string_view name() const noexcept override { return "legacy"; }
    SceneRendererCapabilities capabilities() const override {
        SceneRendererCapabilities result;
        result.diagnosticViewNames = {"Beauty", "Legacy"};
        result.supportsProjectionOffset = true;
        return result;
    }
    void onLoad(const RenderContext&) override {
        loadStep_ = 2;
        events_.push_back("legacy.load");
    }
    bool prepareLoad(const RenderContext&, double budgetMs) override {
        require(budgetMs == 4, "Load budget was altered");
        events_.push_back("legacy.load-step");
        return ++loadStep_ == 2;
    }
    bool reuseScene(const RenderContext&) override { return true; }
    void onSwapchainRecreate(const RenderContext&) override { events_.push_back("legacy.resize"); }
    void onViewportResize(const RenderContext&) override { events_.push_back("legacy.viewport"); }
    void updateFrame(const SceneFrameData&) override { events_.push_back("legacy.update"); }
    void recordScene(const RenderContext& context) override { context.commands->draw(3); }
    void registerStagePasses(RenderFeatureStage stage, RenderGraph& graph, const SceneGraphResources& resources,
                             const RenderContext& context, RenderGraphBlackboard& board) override {
        if (stage == RenderFeatureStage::ComputePrepass)
            board.publish(RenderGraphKey<bool>{"test.geometry-ready"}, true);
        if (stage == RenderFeatureStage::OpaqueScene) {
            registerPasses(graph, resources, context);
            board.publish(sceneColorKey, resources.color);
        }
    }
    void onUnload(const RenderContext&) override {
        require(loadStep_ > 0, "Legacy collector called twice");
        loadStep_ = 0;
        events_.push_back("legacy.unload");
    }
    void appendCaptureManifestFields(std::ostream& output) const override { output << "legacy-identity"; }
    void onFrameSubmitted(std::uint64_t serial) noexcept override {
        events_.push_back("legacy.submit." + std::to_string(serial));
    }
    void onFrameAbandoned() noexcept override { events_.push_back("legacy.abandoned"); }

private:
    Events& events_;
    unsigned loadStep_ = 0;
};

class Feature final : public IExecutableRenderFeature {
public:
    Feature(Events& events, std::string id, bool& failAttach)
        : events_(events), id_(std::move(id)), failAttach_(failAttach) {}
    std::string_view name() const noexcept override { return id_; }
    std::vector<std::string> capabilities() const override {
        if (id_ == "first") return {kPerFrameStudioLight};
        return {};
    }
    RenderFeatureStage stage() const noexcept override {
        return id_ == "first" ? RenderFeatureStage::BeforeScene : RenderFeatureStage::AfterScene;
    }
    void attach(const RenderContext& context) override {
        require(buffer_.buffer == VK_NULL_HANDLE, "Feature attached twice");
        buffer_ = context.allocator->createBuffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        events_.push_back(id_ + ".attach");
        if (id_ == "second" && failAttach_) throw std::runtime_error("partial feature attach");
    }
    void resize(const RenderContext&) override { events_.push_back(id_ + ".resize"); }
    void prepare(const SceneFrameData& frame) override {
        prepareCount_ += 1;
        frameWidth_ = frame.swapchainWidth;
        events_.push_back(id_ + ".prepare");
    }
    void declarePasses(RenderGraph& graph, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard& viewResources) override {
        constexpr RenderGraphKey<unsigned> widthKey{"frame.test.width"};
        if (id_ == "first") {
            require(viewResources.find(RenderGraphKey<bool>{"test.geometry-ready"}), "Geometry producer must run before compute consumers");
            require(!viewResources.find(widthKey), "View inherited a previous frame declaration");
            viewResources.publish(widthKey, frameWidth_);
        } else {
            const auto* width = viewResources.find(widthKey);
            require(width && *width == frameWidth_, "Feature consumed another view's dimensions");
            require(viewResources.find(sceneColorKey), "Scene producer and features must share the view blackboard");
        }
        graph.addCommandPass(id_, [count = prepareCount_, width = frameWidth_](rhi::ICommandRecorder& recorder) {
            recorder.draw(width + count);
        });
    }
    void detach(const RenderContext& context) noexcept override {
        context.allocator->destroyBuffer(buffer_);
        prepareCount_ = 0;
        events_.push_back(id_ + ".detach");
    }

private:
    Events& events_;
    std::string id_;
    bool& failAttach_;
    rhi::GpuBuffer buffer_;
    unsigned prepareCount_ = 0;
    unsigned frameWidth_ = 0;
};

struct Fixture {
    Events events;
    bool failAttach = false;
    rhi::NullRhi backend;
    RenderContext context;
    SceneRendererRegistry renderers;
    ExecutableRenderFeatureRegistry features;

    Fixture() {
        events.reserve(64);
        context.rhi = &backend;
        context.allocator = &backend.allocator();
        renderers.registerFactory({"legacy", SceneRendererRegistry::kApiVersion, {}, {}},
                                  [&] { return std::make_unique<Legacy>(events); });
        features.registerFactory({"first", 1, {}, {}},
                                 [&] { return std::make_unique<Feature>(events, "first", failAttach); });
        features.registerFactory({"second", 1, {}, {"first"}},
                                 [&] { return std::make_unique<Feature>(events, "second", failAttach); });
    }

    std::unique_ptr<ISceneRenderer> make(std::vector<std::string> selection) {
        return createRenderPipeline(renderers, features, {"legacy", std::move(selection)});
    }
};

Events record(ISceneRenderer& renderer, const RenderContext& context, unsigned width) {
    SceneFrameData frame;
    frame.swapchainWidth = width;
    renderer.updateFrame(frame);
    RenderGraph graph;
    SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                  graph.addResource("normal"), graph.addResource("shadow")};
    renderer.registerPasses(graph, resources, context);
    std::string error;
    if (!graph.compile(error)) throw std::runtime_error(error);
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder);
    Events result;
    for (auto pass : graph.executionOrder()) result.push_back(graph.passes()[pass].name);
    for (const auto& call : recorder.calls) {
        if (call.name == "draw") result.push_back(call.detail);
    }
    return result;
}

void studioLightDispatch() {
    struct Dynamic final : Legacy, IStudioLightReceiver {
        explicit Dynamic(Events& events) : Legacy(events), trace(events) {}
        bool acceptsStudioLight(const SkySettings&) const override { return true; }
        void replaceStudioLight(const SkySettings&, const EnvironmentImage& image) override {
            trace.push_back("update." + image.description);
        }
        Events& trace;
    };
    Fixture f;
    SkySettings sky;
    EnvironmentImage image;
    image.description = "studio";
    const auto update = [&](ISceneRenderer& renderer, bool permitted) {
        auto& target = dynamic_cast<IStudioLightReceiver&>(renderer);
        require(!target.acceptsStudioLight(sky), "Closed view accepted a light");
        renderer.onLoad(f.context);
        require(target.acceptsStudioLight(sky) == permitted, "Incorrect light refresh capability");
        const auto count = f.events.size();
        if (permitted) {
            target.replaceStudioLight(sky, image);
            require(f.events.size() == count + 1 && f.events.back() == "update.studio", "Expected one update");
        } else {
            rejected([&]{ target.replaceStudioLight(sky, image); }, "full environment reload");
            require(f.events.size() == count, "Unsupported feature saw a partial light change");
        }
        renderer.onUnload(f.context);
        require(!target.acceptsStudioLight(sky), "Unloaded view accepted a light");
    };
    update(*f.make({}), false);
    const auto make = [&](std::vector<std::string> selected) {
        return composeRenderPipeline([&]{ return std::make_unique<Dynamic>(f.events); }, f.features,
                                     {"test.dynamic", std::move(selected)});
    };
    update(*make({}), true);
    update(*make({"first"}), true);
    update(*make({"first", "second"}), false);
}

void registryAndRollback() {
    Fixture f;
    rejected([&] { f.features.registerFactory({"first", 1, {}, {}}, [] { return std::unique_ptr<Feature>{}; }); },
             "Duplicate extension ID");
    rejected([&] { f.make({"first", "first"}); }, "Duplicate selected render feature");
    rejected([&] { f.make({"second"}); }, "missing selected dependency");
    rejected([&] { f.make({"unknown"}); }, "Unknown render feature");
    rejected([&] { (void)createRenderPipeline(f.renderers, f.features, {"unknown", {}}); }, "Unknown extension ID");
    require(f.events.empty(), "Rejected selections must not start a view");
    auto cancelled = f.make({"first"});
    require(!cancelled->prepareLoad(f.context, 4), "First step unexpectedly opened the view");
    rejected([&] { cancelled->updateFrame({}); }, "Render pipeline is not ready");
    cancelled->onUnload(f.context);
    cancelled->onUnload(f.context);
    require(f.events == Events{"legacy.load-step", "legacy.unload"}, "Cancelled load must close once");
    f.events.clear();

    f.failAttach = true;
    auto renderer = f.make({"second", "first"});
    require(!renderer->prepareLoad(f.context, 4), "Legacy incremental state was lost");
    require(f.events == Events{"legacy.load-step"}, "Features attached before legacy readiness");
    rejected([&] { renderer->prepareLoad(f.context, 4); }, "partial feature attach");
    require(f.events == Events{"legacy.load-step", "legacy.load-step", "first.attach", "second.attach",
                              "second.detach", "first.detach", "legacy.unload"}, "Partial attach rollback order");
    require(f.context.allocator->statistics().liveBuffers == 0, "Partial attach leaked an allocation");
    renderer->onUnload(f.context);
    f.failAttach = false;
    renderer->onLoad(f.context);
    renderer->onUnload(f.context);
    require(f.context.allocator->statistics().liveBuffers == 0, "Retry leaked an allocation");
    std::cout << "registry rejection, incremental readiness, reverse rollback, retry\n";
}

void legacyAndIndependentViews() {
    Fixture f;
    auto legacy = f.make({});
    require(legacy->name() == "legacy" && legacy->diagnosticViewName(1) == "Legacy"
            && legacy->capabilities().supportsProjectionOffset, "Legacy identity or capabilities changed");
    std::ostringstream manifest;
    legacy->appendCaptureManifestFields(manifest);
    require(manifest.str() == "legacy-identity", "Legacy capture metadata was dropped");
    legacy->onLoad(f.context);
    require(legacy->reuseScene(f.context), "Legacy reuse was dropped");
    const auto baseline = record(*legacy, f.context, 160);
    legacy->onFrameSubmitted(7);
    legacy->onFrameAbandoned();
    require(f.events.end()[-2] == "legacy.submit.7" && f.events.back() == "legacy.abandoned",
            "Legacy frame history callbacks were dropped");
    legacy->onUnload(f.context);
    require(baseline.size() == 2 && baseline.front() == "legacy", "Legacy graph path changed");

    auto first = f.make({"first"});
    auto second = f.make({"second", "first"});
    first->onLoad(f.context);
    second->onLoad(f.context);
    const auto firstPass = record(*first, f.context, 160);
    const auto secondPass = record(*second, f.context, 320);
    require(firstPass.size() == 4 && firstPass[0] == "first" && firstPass[1] == "legacy",
            "First feature graph order changed");
    require(secondPass.size() == 6 && secondPass[0] == "first" && secondPass[1] == "legacy"
            && secondPass[2] == "second", "Second feature graph order changed");
    require(secondPass[3] == secondPass[5] && firstPass[2] != secondPass[3],
            "Prepared recording does not carry isolated view dimensions");
    first->onSwapchainRecreate(f.context);
    require(f.events.end()[-2] == "legacy.resize" && f.events.back() == "first.resize",
            "Feature resize was dropped");
    first->onViewportResize(f.context);
    require(f.events.end()[-2] == "legacy.viewport" && f.events.back() == "first.resize",
            "Resizing a viewport must notify the renderer and attached features");
    first->onUnload(f.context);
    require(f.context.allocator->statistics().liveBuffers == 2, "Unloading one view retired another");
    first->onLoad(f.context);
    require(record(*first, f.context, 160) == firstPass, "Reopening reused stale view frame state");
    require(record(*second, f.context, 320) != secondPass, "Other view stopped advancing");
    first->onUnload(f.context);
    second->onUnload(f.context);
    require(f.context.allocator->statistics().liveBuffers == 0, "Closing views leaked allocations");
    std::cout << "legacy forwarding, NullRhi order, two independent views and reopen\n";
}

void builtinIds() {
    static_assert(static_cast<unsigned>(SceneType::Character) == 0);
    static_assert(static_cast<unsigned>(SceneType::Blackhole) == 1);
    static_assert(static_cast<unsigned>(SceneType::Sample) == 2);
    static_assert(static_cast<unsigned>(SceneType::PathTracing) == 3);
    RenderSettings settings;
    const RenderPipelineSelection selected{"blackhole", {"sample.shadow-clear"}};
    settings.pipeline = selected;
    auto level = encodeLevelRenderSettings(settings);
    RenderSettings loaded;
    decodeLevelRenderSettings(loaded, level);
    require(loaded.pipeline == settings.pipeline && BuiltinRendererCatalog::documentRendererId(loaded, false) == "blackhole",
            "Explicit level selection did not survive round trip");
    require(BuiltinRendererCatalog::createDocumentPipeline(loaded, "sample")->name() == "blackhole",
            "Explicit base pipeline did not override the mesh fallback");
    rejected([&]{ auto invalid = level; invalid["featureIds"] = {"x","x"}; decodeLevelRenderSettings(loaded, invalid); },
             "duplicate render feature");
    const auto file = std::filesystem::temp_directory_path() /
        ("azure-pipeline-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".azscene");
    SceneDocument scene;
    scene.renderSettings = settings;
    SceneNode environment;
    environment.id = "ocean";
    auto ocean = runtimeComponentRegistry().defaults(OceanSurfaceComponent::kTypeId);
    ocean["data"]["waveHeightMeters"] = 2.5;
    ocean["data"]["surfaceRoughness"] = .21;
    ocean["data"]["skyReflectionStrength"] = .55;
    auto atmosphere=runtimeComponentRegistry().defaults(AtmosphereComponent::kTypeId);
    atmosphere["data"]["enabled"]=true;
    atmosphere["data"]["driveDirectionalLight"]=true;
    atmosphere["data"]["sunDirection"]={0.,.6,-.8};
    atmosphere["data"]["sunDiskRadiusDegrees"] = 5.0;
    auto clouds = runtimeComponentRegistry().defaults(VolumetricCloudComponent::kTypeId);
    clouds["data"]["shapeScale"] = .42;
    auto water = runtimeComponentRegistry().defaults(WaterMediumComponent::kTypeId);
    water["data"]["absorptionPerMeter"] = {.2,.11,.02};
    water["data"]["volumeRadii"] = {4.,6.,3.5};
    water["data"]["refractiveIndex"] = 1.34;
    water["data"]["windowSlopeScale"] = .25;
    environment.renderComponents=runtimeComponentRegistry().projectRenderComponents({
        {OceanSurfaceComponent::kTypeId,ocean},{AtmosphereComponent::kTypeId,atmosphere},
        {VolumetricCloudComponent::kTypeId,clouds},{WaterMediumComponent::kTypeId,water}});
    scene.nodes.push_back(environment);
    SceneLight sun;sun.id="sun";sun.nodeId=environment.id;sun.shape.type=LightKind::Directional;
    scene.lights.push_back(sun);
    scene.save(file);
    auto reopened = SceneDocument::load(file);
    std::filesystem::remove(file);
    const auto snapshot=reopened.renderDescription();
    const auto direction=snapshot.lights.at(0).shape.direction;
    require(std::abs(direction[1]+.6F)<1e-5F && std::abs(direction[2]-.8F)<1e-5F,
            "Directional mesh lighting did not follow the authored world-space sun");
    const auto projected = snapshot.nodes.at(0).renderComponents;
    require(projected && projected->get<OceanSurfaceComponent>() && projected->get<OceanSurfaceComponent>()->waveHeightMeters == 2.5F,
            "Authored ocean component did not reach the reopened render scene");
    require(projected->get<OceanSurfaceComponent>()->surfaceRoughness == .21F
                && projected->get<OceanSurfaceComponent>()->skyReflectionStrength == .55F,
            "Authored water optics did not reach the reopened render scene");
    const auto authoredAtmosphere = projected->get<AtmosphereComponent>();
    const auto authoredClouds = projected->get<VolumetricCloudComponent>();
    const auto medium = projected->get<WaterMediumComponent>();
    require(medium && medium->refractiveIndex==1.34F && medium->windowSlopeScale==.25F
            && medium->volumeRadii[2]==3.5F
            && medium->absorptionPerMeter[1]==.11F, "Water parameters were lost on reopening a scene");
    require(authoredAtmosphere && authoredAtmosphere->sunDiskRadiusDegrees == 5.F
                && authoredClouds && authoredClouds->shapeScale == .42F,
            "Authored sky parameters did not reach the reopened render scene");
    require(reopened.renderSettings.pipeline == settings.pipeline, "Scene document lost its selected features");
    const auto registry = BuiltinRendererCatalog::createRegistry();
    for (const auto id : {"character", "blackhole", "sample", "pathtracing"}) {
        require(registry.create(id)->name() == id, "Builtin pipeline ID changed");
        require(std::string_view(sceneTypeName(sceneTypeFromString(id))) == id, "Old CLI ID changed");
    }
    require(BuiltinRendererCatalog::documentRendererId(SceneType::Character, false) == "sample",
            "Empty document fallback changed");
    require(BuiltinRendererCatalog::documentRendererId(SceneType::Sample, true) == "character",
            "Mesh document fallback changed");
    std::cout << "four builtin IDs and legacy document mappings\n";
}

struct SampleRecording {
    Events passes;
    Events commands;
    unsigned draws = 0;
    unsigned renderPasses = 0;
};

SampleRecording captureView(const RenderContext& context, RenderViewService::Factory factory,
                            const std::string& id) {
    RenderViewService views(context, std::move(factory), [] {});
    RenderViewDescriptor descriptor;
    descriptor.rendererId = id;
    descriptor.extent = {64, 48};
    descriptor.settings.antiAliasing = 0;
    const auto handle = views.create(descriptor);
    const auto capture = [&](std::uint64_t serial) {
        RenderGraph graph;
        views.request(handle);
        views.schedule(graph, {}, context, serial);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
        require(views.submitted(serial), "Sample view submission did not commit");
        views.complete(serial);
        SampleRecording result;
        for (const auto pass : graph.executionOrder()) result.passes.push_back(graph.passes()[pass].name);
        for (const auto& call : recorder.calls) {
            if (call.name == "imageBarrier" || call.name == "bufferBarrier") continue;
            result.commands.push_back(call.name);
            if (call.name == "draw") ++result.draws;
            if (call.name == "beginRenderPass") ++result.renderPasses;
        }
        return result;
    };
    auto result = capture(1);
    views.resize(handle, {80, 48});
    require(capture(2).draws == result.draws, "Sample features were lost on resize");
    views.release(handle);
    views.complete(2);
    require(context.allocator->statistics().liveBuffers == 0
            && context.allocator->statistics().liveImages == 0, "Sample view leaked an allocation");
    return result;
}

class CloudReflectionProbe final : public IExecutableRenderFeature {
public:
    std::optional<internal::Matrix4> reflection,history;
    CloudShadowBinding shadow{};
    internal::Matrix4 currentVP{};

    std::string_view name() const noexcept override { return "test.cloud-reflection"; }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override {}
    void detach(const RenderContext&) noexcept override {}
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard& board) override {
        currentVP = board.require(RenderGraphKey<FeatureViewMatrices>{"view.projection-matrices"}).viewProjection;
        shadow = board.require(cloudGroundShadow);
        const auto* prior = board.find(cloudHistoryProjection);
        history = prior ? std::optional{*prior} : std::nullopt;
        const auto* field = board.find(cloudReflection);
        reflection = field ? std::optional{field->currentWorldToPriorClip} : std::nullopt;
    }
};

void checkShadowProjection(const CloudShadowBinding& shadow,const internal::Vector3& source) {
    require(shadow.sunDirection==source,"Cloud shadow lookup and generation must share the light direction");
    const auto offset=shadow.groundToCloudOffsetXZ();
    const double length=std::hypot(double(source[0]),double(source[1]),double(source[2]));
    const double distance=shadow.heightMeters/std::max(.12,double(source[1])/length);
    for(int axis : {0,1}){
        const double projected=distance*source[axis*2]/length;
        const double errorTexels=std::abs(projected-offset[axis])*128./shadow.spanMeters;
        require(errorTexels<=.01,"Back-projected shadow UV misses the generating ray by over 0.01 texel");
    }
}

void checkCloudProjection(const internal::Matrix4& published, const internal::Matrix4& previous,
                          const VolumetricCloudComponent& clouds, double dt) {
    const double angle = clouds.windDirectionDegrees * std::acos(-1.) / 180.;
    const double drift = clouds.windSpeedMetersPerSecond * dt;
    const auto clip = [](const internal::Matrix4& m, const std::array<double,3>& p, int row) {
        return m[row]*p[0] + m[4+row]*p[1] + m[8+row]*p[2] + m[12+row];
    };
    for(const std::array<double,3> point : {std::array<double,3>{360.,820.,-2800.}, {-180.,990.,-3500.}}) {
        const std::array<double,3> old{point[0]-drift*std::cos(angle),point[1],point[2]-drift*std::sin(angle)};
        for(int row=0;row<2;++row) {
            const double actual = clip(published,point,row) / clip(published,point,3);
            const double expected = clip(previous,old,row) / clip(previous,old,3);
            require(std::abs(actual-expected)*(row==0?960.:540.)<=.01,
                    "Reflected clouds must follow the previous wind-advected point within 0.01 px at 1080p");
        }
    }
}

void cloudReflectionLighting(const RenderContext& context) {
    CloudReflectionProbe* probe = nullptr;
    RenderViewService views(context, [&](const std::string& renderer) {
        auto features = BuiltinRendererCatalog::createFeatureRegistry();
        features.registerFactory({"test.cloud-reflection",1,{},{}}, [&] {
            auto feature = std::make_unique<CloudReflectionProbe>();
            probe = feature.get();
            return feature;
        });
        return composeRenderPipeline([] { return std::make_unique<SampleSceneRenderer>(SampleSceneMode::ClearColor); },
            features,{renderer,{"environment.atmosphere","environment.fft-ocean","environment.volumetric-clouds","test.cloud-reflection"}});
    }, [] {});
    RenderViewDescriptor descriptor;
    descriptor.rendererId="sample";
    descriptor.extent={64,48};
    descriptor.settings.antiAliasing=0;
    descriptor.useFrameScene=true;
    const auto handle=views.create(descriptor);

    AtmosphereComponent atmosphere;
    atmosphere.enabled=true;
    const EnvironmentSun fallback;
    atmosphere.sunDirection=fallback.direction;
    atmosphere.solarIrradiance=fallback.irradiance;
    std::uint64_t serial=0;
    VolumetricCloudComponent clouds;
    double time = 0.;
    auto checkFrame=[&](bool expected,const char* reason,double dt=1./60.) {
        const auto previousVP = serial ? probe->currentVP : internal::Matrix4{};
        auto components=std::make_shared<scene::RenderComponentSet>();
        components->values.emplace(AtmosphereComponent::kTypeId,atmosphere);
        components->values.emplace(VolumetricCloudComponent::kTypeId,clouds);
        auto snapshot=std::make_shared<scene::SceneDescription>();
        snapshot->nodes.emplace_back().renderComponents=components;
        SceneFrameData frame;
        frame.sceneSnapshot=snapshot;
        ++serial;
        time += dt;
        frame.timeSeconds=time;
        RenderGraph graph;
        views.request(handle);
        views.schedule(graph,frame,context,serial);
        std::string error;
        if(!graph.compile(error)) throw std::runtime_error(error);
        const auto& passes=graph.passes();
        auto surface=std::find_if(passes.begin(),passes.end(),[](const auto& pass) {
            return pass.name=="ocean.projected-grid";
        });
        require(surface!=passes.end(),"The composed view must draw the ocean");
        const bool readsPrior=std::any_of(surface->uses.begin(),surface->uses.end(),[&](const auto& use) {
            return !use.write && graph.resources().at(use.resource).name=="clouds.prior-color";
        });
        require(!readsPrior,"Water must never sample a stale cloud frame");
        const bool readsCurrent=std::any_of(surface->uses.begin(),surface->uses.end(),[&](const auto& use) {
            return !use.write && graph.resources().at(use.resource).name=="clouds.color";
        });
        const bool rebuild=std::any_of(passes.begin(),passes.end(),[](const auto& pass) {
            return pass.name=="atmosphere.transmittance";
        });
        require(readsCurrent!=rebuild,"Water must sample current cloud radiance whenever optical tables are stable");
        require(probe->history.has_value()==expected,reason);
        require(probe->reflection.has_value(),"Cloud reflection transform is missing");
        checkCloudProjection(*probe->reflection,probe->currentVP,clouds,0.);
        checkShadowProjection(probe->shadow,atmosphere.enabled?atmosphere.sunDirection:fallback.direction);
        if(expected){
            checkCloudProjection(*probe->history,previousVP,clouds,dt);
        }
        const auto trace=std::find_if(passes.begin(),passes.end(),[](const auto& pass) {
            return pass.name=="clouds.quarter-trace";
        });
        const auto march=std::find_if(passes.begin(),passes.end(),[](const auto& pass) {
            return pass.name=="clouds.ray-march";
        });
        require(trace!=passes.end() && march!=passes.end() && trace<march,
                "Missing quarter-resolution cloud transport");
        require(march<surface,"Current cloud light must precede water");
        for(auto stage:{trace,march}) {
            require(std::any_of(stage->uses.begin(),stage->uses.end(),[&](const auto& use) {
                return !use.write && graph.resources().at(use.resource).name=="clouds.ground-shadow";
            }),"Light shaft integration requires the current cloud shadow");
        }
        for(const auto* name:{"clouds.quarter-scattering","clouds.quarter-distance"}) {
            const auto output=std::find_if(trace->uses.begin(),trace->uses.end(),[&](const auto& use) {
                return use.write && graph.resources().at(use.resource).name==name;
            });
            require(output!=trace->uses.end() && std::any_of(march->uses.begin(),march->uses.end(),[&](const auto& use) {
                return !use.write && use.resource==output->resource;
            }),"Cloud reconstruction must consume both current transport images");
        }
        const bool resolves=std::any_of(passes.begin(),passes.end(),[](const auto& pass) {
            return pass.name=="clouds.temporal-resolve";
        });
        require(resolves==expected,"Cloud resolve must honor lighting history");
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
        require(views.submitted(serial),"Cloud history frame was not submitted");
        views.complete(serial);
    };
    checkFrame(false,"A new ocean view has no cloud reflection history");
    checkFrame(true,"Stable atmosphere must reuse the previous clouds");
    atmosphere.rayleighScaleHeightMeters*=.9F;
    checkFrame(false,"Water sampled old cloud lighting while optical tables rebuilt");
    checkFrame(true,"Water must recover after the new optical tables were submitted");
    atmosphere.enabled=false;
    checkFrame(false,"Water reused atmospheric cloud lighting after atmosphere was disabled");
    checkFrame(true,"Standalone clouds must provide reflection history");
    atmosphere.enabled=true;
    checkFrame(false,"Water reused standalone cloud lighting after atmosphere was enabled");
    checkFrame(true,"Water must recover after atmospheric clouds were submitted");
    clouds.windDirectionDegrees=37.F;
    checkFrame(false,"Wind direction change must invalidate old clouds");
    views.setCamera(handle,{4,3,8},{0,2,-40});
    checkFrame(true,"Oblique wind reprojects across camera motion",1./15.);
    checkFrame(true,"A paused simulation has no wind displacement",0.);
    clouds.windSpeedMetersPerSecond=0.F;
    checkFrame(false,"Wind speed change must invalidate old clouds");
    checkFrame(true,"Still clouds must retain the previous camera projection",1./15.);
    atmosphere.sunDirection={.0899F,.291F,-.9525F};
    checkFrame(false,"Authored sun changes cloud lighting");
    atmosphere.sunDirection={.8F,.04F,-.55F};
    checkFrame(false,"Low sun changes cloud lighting");
    atmosphere.sunDirection[1]+=.003F;
    checkFrame(true,"Small sun motion should preserve projected cloud history");
    views.release(handle);
    views.complete(serial);
    const auto allocated=context.allocator->statistics();
    require(allocated.liveBuffers==0 && allocated.liveImages==0,"Cloud reflection fixture leaked resources");
}

class WaterBackgroundProbe final : public IExecutableRenderFeature {
public:
    std::optional<bool> requested;
    std::string_view name() const noexcept override { return "test.water-background"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override { requested.reset(); }
    void detach(const RenderContext&) noexcept override {}
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard& board) override {
        const auto* sky = board.find(requestCloudBackground);
        requested = sky && *sky;
    }
};

void waterBoundary(const RenderContext& context) {
    WaterBackgroundProbe* probe = nullptr;
    RenderViewService views(context, [&](const std::string& renderer) {
        auto features = BuiltinRendererCatalog::createFeatureRegistry();
        features.registerFactory({"test.water-background",1,{},{}}, [&] {
            auto feature = std::make_unique<WaterBackgroundProbe>();
            probe = feature.get();
            return feature;
        });
        return composeRenderPipeline([] { return std::make_unique<SampleSceneRenderer>(SampleSceneMode::ClearColor); },
            features, {renderer,{"environment.atmosphere","environment.fft-ocean","environment.water-medium",
                                 "test.water-background"}});
    }, [] {});
    RenderViewDescriptor descriptor;
    descriptor.rendererId="sample";
    descriptor.extent={64,48};
    descriptor.settings.antiAliasing=0;
    descriptor.useFrameScene=true;
    const auto handle=views.create(descriptor);
    std::uint64_t serial=0;
    auto check = [&](bool enabled, bool bounded, bool sameNode, bool cancel,
                     bool detail=true, int diagnostic=0, bool day=true) {
        WaterMediumComponent medium;
        medium.enabled=enabled;
        medium.boundedByOcean=bounded;
        medium.causticStrength=detail ? 1.F : 0.F;
        medium.snowDensity=detail ? 1.F : 0.F;
        medium.wideGlow=detail ? .15F : 0.F;
        medium.diagnostic=diagnostic;
        auto water=std::make_shared<scene::RenderComponentSet>();
        auto surface=sameNode ? water : std::make_shared<scene::RenderComponentSet>();
        water->values.emplace(WaterMediumComponent::kTypeId,medium);
        OceanSurfaceComponent ocean;
        ocean.enabled=bounded;
        surface->values.emplace(OceanSurfaceComponent::kTypeId,ocean);
        AtmosphereComponent sky;
        sky.enabled=true;
        sky.sunDirection={0.F,day ? .8F : -.8F,-.6F};
        surface->values.emplace(AtmosphereComponent::kTypeId,sky);
        auto snapshot=std::make_shared<scene::SceneDescription>();
        snapshot->nodes.emplace_back().renderComponents=surface;
        if (!sameNode) snapshot->nodes.emplace_back().renderComponents=water;
        SceneFrameData frame;
        frame.sceneSnapshot=snapshot;
        frame.timeSeconds=double(++serial)/60.;
        RenderGraph graph;
        views.request(handle);
        views.schedule(graph,frame,context,serial);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        Events names;
        for (const auto i : graph.executionOrder()) names.push_back(graph.passes().at(i).name);
        const auto index = [&](const char* pass) { return std::find(names.begin(),names.end(),pass); };
        const bool active=enabled && (sameNode || !bounded);
        require(probe && probe->requested == (active && bounded),
                "Only an active ocean boundary may request clouds behind opaque geometry");
        require((index("ocean.lens-side")!=names.end())==(active && bounded),
                "Only bounded water should classify the near plane");
        require((index("ocean.two-sided-interface")!=names.end())==(active && bounded),
                "Unexpected two-sided water attachment");
        require((index("ocean.projected-grid")!=names.end())==(!active && bounded),
                "Disabled or misplaced medium must preserve the default ocean");
        require((index("water.path")!=names.end())==active && (index("water.resolve")!=names.end())==active,
                "Path and resolve must be scoped to an active medium");
        const bool flux=active && detail && day && bounded && (diagnostic==0 || diagnostic>=5);
        const bool glow=active && detail && diagnostic==0;
        const bool snow=active && detail && (diagnostic==0 || diagnostic==7);
        const bool light=active && day && (diagnostic==0 || diagnostic==5);
        require((index("water.caustics")!=names.end())==flux,"Caustics need waves and a visible sun");
        require((index("water.wide-glow")!=names.end())==glow,"Unexpected wide glow pass");
        require((index("water.snow")!=names.end())==snow,"Unexpected particle pass");
        require((index("water.single-scatter")!=names.end())==light,"Unexpected light integration");
        if (flux) require(index("water.caustics")<index("water.resolve") &&
                          (!light || index("water.caustics")<index("water.single-scatter")),
                          "Resolve and scatter must use the current refraction chart");
        if (glow) require(index("water.path")<index("water.wide-glow") &&
                          index("water.wide-glow")<index("water.resolve") &&
                          (!light || index("water.single-scatter")<index("water.wide-glow")),
                          "Wide glow must follow the active light and path passes");
        if (snow) require(index("water.resolve")<index("water.snow"),"Particles must blend over resolved water");
        if (active) {
            require(index("water.path") < index("water.resolve"),"Resolve cannot precede water paths");
            if (bounded) require(index("ocean.lens-side") < index("ocean.two-sided-interface") &&
                                 index("ocean.two-sided-interface") < index("water.path"),
                                 "The medium must consume this frame's displaced interface");
        }
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
        if (cancel) require(views.cancel(serial),"Water view could not abandon pending work");
        else {
            require(views.submitted(serial),"Water view submission failed");
            views.complete(serial);
        }
    };
    check(false,true,true,false);
    check(true,true,false,false);
    check(true,true,true,true);
    views.resize(handle,{77,49});
    check(true,true,true,false);
    check(true,true,true,false,false);
    check(true,true,true,false,true,2);
    check(true,true,true,false,true,5);
    check(true,true,true,false,true,6);
    check(true,true,true,false,true,7);
    check(true,true,true,false,true,0,false);
    check(true,false,false,false);
    check(true,true,true,false);
    check(false,true,true,false);
    views.release(handle);
    views.complete(serial);
    require(!context.allocator->statistics().liveBuffers && !context.allocator->statistics().liveImages,
            "Water view retained allocations after a resize and cancellation");
}

void sampleColorTimestamps(RenderContext context) {
    context.sceneRenderPass = reinterpret_cast<VkRenderPass>(2);
    context.sceneFramebuffer = reinterpret_cast<VkFramebuffer>(3);
    context.renderExtent = {64, 48};
    context.timestampQueryPool = reinterpret_cast<VkQueryPool>(4);
    const auto verify = [&](std::unique_ptr<ISceneRenderer> renderer, const Events& timed) {
        renderer->onLoad(context);
        for (const bool enabled : {true, false}) {
            context.gpuTimingEnabled = enabled;
            renderer->updateFrame({});
            RenderGraph graph;
            SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                          graph.addResource("normal"), graph.addResource("shadow")};
            renderer->registerPasses(graph, resources, context);
            std::string error;
            if (!graph.compile(error)) throw std::runtime_error(error);
            rhi::NullCommandRecorder recorder;
            graph.execute(&recorder);
            Events events;
            for (const auto& call : recorder.calls) {
                if (call.name == "draw") events.push_back("draw");
                if (call.name == "writeTimestamp") events.push_back(call.detail.substr(0, call.detail.find(' ')));
            }
            require(events == (enabled ? timed : Events{"draw"}),
                    "Only the primary scene color producer may write the view's timestamp pair");
        }
        renderer->onUnload(context);
    };
    verify(BuiltinRendererCatalog::createPipeline({kSampleFeaturePipeline, {kSampleWorldSky}}),
           {"query=1", "draw", "query=2"});
    verify(composeRenderPipeline([] { return std::make_unique<SampleSceneRenderer>(SampleSceneMode::ClearColor); },
                                 BuiltinRendererCatalog::createFeatureRegistry(), {"test.clear", {kSampleWorldSky}}),
           {"draw", "query=1", "query=2"});
}

void existingSampleFeatures(const std::string& shaders) {
    rhi::NullRhi backend;
    RenderContext context;
    context.device = reinterpret_cast<VkDevice>(1);
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.normalFormat = VK_FORMAT_R8G8B8A8_UNORM;
    context.depthFormat = context.shadowFormat = VK_FORMAT_D32_SFLOAT;
    context.shadowMapSize = 32;
    context.maxFramesInFlight = 1;
    sampleColorTimestamps(context);
    cloudReflectionLighting(context);
    waterBoundary(context);

    const auto catalog = BuiltinRendererCatalog::createRegistry();
    const auto standard = [&catalog](const std::string& id) { return catalog.create(id); };
    const auto legacy = captureView(context, [](const std::string&) {
        return adaptLegacyRenderer(std::make_unique<SampleSceneRenderer>());
    }, "sample");
    const auto sample = captureView(context, standard, "sample");
    require(sample.commands == legacy.commands, "Default sample changed legacy draw commands");
    const auto composed = captureView(context, standard, "sample.features");
    require(composed.commands == legacy.commands, "The composed sample changed old draw commands");
    const auto hasPass = [](const SampleRecording& recording, const char* name) {
        return std::find(recording.passes.begin(), recording.passes.end(), name) != recording.passes.end();
    };
    require(hasPass(composed, "sample.shadow-clear") && hasPass(composed, "sample.world-sky"),
            "Sample pipeline did not register both production passes");

    const auto selected = [&context](std::vector<std::string> features) {
        return captureView(context, [features = std::move(features)](const std::string& id) {
            return BuiltinRendererCatalog::createPipeline({id, features});
        }, "sample.features");
    };
    const auto skyOnly = selected({"sample.world-sky"});
    const auto shadowOnly = selected({"sample.shadow-clear"});
    const auto empty = selected({});
    require(!hasPass(skyOnly, "sample.shadow-clear") && skyOnly.draws == composed.draws
            && skyOnly.renderPasses + 1 == composed.renderPasses, "Shadow was not independently disabled");
    require(!hasPass(shadowOnly, "sample.world-sky") && shadowOnly.draws + 1 == composed.draws
            && shadowOnly.renderPasses == composed.renderPasses, "Sky was not independently disabled");
    require(empty.draws == shadowOnly.draws && empty.renderPasses == skyOnly.renderPasses,
            "The base color clear must remain when features are disabled");
    rejected([] { (void)BuiltinRendererCatalog::createPipeline({"sample.features", {"sample.world-sky",
                  "sample.world-sky"}}); }, "Duplicate selected render feature");

    auto invalid = context;
    invalid.shaderDirectory += "/missing-sky-shaders";
    invalid.sceneRenderPass = reinterpret_cast<VkRenderPass>(2);
    auto view = BuiltinRendererCatalog::createPipeline({"sample.features", {"sample.shadow-clear", "sample.world-sky"}});
    bool failed = false;
    try {
        view->onLoad(invalid);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    require(failed, "Bad shader path did not fail mount");
    view->onUnload(invalid);
    require(context.allocator->statistics().liveBuffers == 0
            && context.allocator->statistics().liveImages == 0, "Failed real sky mount leaked an allocation");
    std::cout << "existing Sample route, both passes, independent toggles, resize and shader-failure rollback\n";
}
}  // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Shader directory required");
    registryAndRollback();
    studioLightDispatch();
    legacyAndIndependentViews();
    builtinIds();
    existingSampleFeatures(argv[1]);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

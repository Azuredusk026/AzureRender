#include "extensions/RenderPipeline.hpp"
#include "render/graph/RenderGraphSnapshot.hpp"
#include "rhi/NullRhi.hpp"
#include "../support/FourNodeOrders.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Id = RenderGraph::PassId;
using Event = RenderPassEvent;
using Phase = RenderFeatureStage;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class Scene : public ISceneRenderer {
public:
    std::string_view name() const noexcept override { return "scene"; }
    SceneRendererCapabilities capabilities() const override { return {}; }
    void onLoad(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData&) override {}
    void recordScene(const RenderContext&) override {}
    void onUnload(const RenderContext&) override {}
    void registerPasses(RenderGraph& graph, const SceneGraphResources& res, const RenderContext&) override {
        const auto pass = graph.addCommandPass("scene", [](auto& cmd) { cmd.draw(3); }, true);
        graph.read(pass, res.shadow);
        graph.write(pass, res.color);
    }
};

// All probes opt into the same legacy stage. Only their event hints differ.
class Probe final : public IExecutableRenderFeature {
public:
    Probe(std::string id, Event event) : id_(std::move(id)), event_(event) {}
    std::string_view name() const noexcept override { return id_; }
    Event passEvent(Phase) const noexcept override { return event_; }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override {}
    void detach(const RenderContext&) noexcept override {}
    void declarePasses(RenderGraph& graph, const SceneGraphResources& res, const RenderContext&,
                       RenderGraphBlackboard&) override {
        const auto pass = graph.addCommandPass(id_, [](auto& cmd) { cmd.draw(6); }, true);
        if (event_ == Event::BeforeShadows) graph.write(pass, res.shadow);
        if (event_ == Event::BeforePostProcess) {
            graph.read(pass, res.color);
            graph.write(pass, res.normal);
        }
    }
private:
    std::string id_;
    Event event_;
};

void mixedEvents() {
    class Composite final : public Scene {
    public:
        const std::vector<IExecutableRenderFeature*>* sceneFeatures() const noexcept override { return &features; }
    private:
        Probe before{"before", Event::BeforeGbuffer};
        Probe after{"after", Event::AfterGbuffer};
        std::vector<IExecutableRenderFeature*> features{&after, &before};
    };
    ExecutableRenderFeatureRegistry registry;
    registry.registerFactory({"external", 1, {}, {}},
                             [] { return std::make_unique<Probe>("external", Event::Gbuffer); });
    auto pipeline = composeRenderPipeline([] { return std::make_unique<Composite>(); }, registry,
                                          {"scene", {"external"}});
    RenderContext context;
    pipeline->onLoad(context);
    pipeline->updateFrame({});
    RenderGraph graph;
    SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                  graph.addResource("normal"), graph.addResource("shadow")};
    pipeline->registerPasses(graph, resources, context);
    const auto& passes = graph.passes();
    check(passes.size() == 3 && passes[0].name == "before" && passes[1].name == "external" &&
              passes[2].name == "after", "Built-in and external events must interleave without a second scene pass");
    pipeline->onUnload(context);
}

void checkPassOrder(const test::FourNodeOrders& input) {
    RenderGraph graph;
    for (auto i : input.nodes)
        graph.addCommandPass(std::to_string(i), [i](auto& cmd) { cmd.draw(i + 1); }, true);
    for (auto a : input.nodes)
        for (auto b : input.nodes)
            if (input.before[a][b]) graph.dependsOn(b, a);

    std::string error;
    const bool compiled = graph.compile(error);
    if (input.valid.empty()) {
        check(!compiled && error.find("cycle") != std::string::npos && graph.executionOrder().empty(),
              "Cyclic pass graph published an execution plan");
        return;
    }
    const auto& first = input.valid.front();
    const auto& order = graph.executionOrder();
    check(compiled && std::equal(first.begin(), first.end(), order.begin(), order.end()),
          "The earliest legal declaration order was lost");
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder);
    std::vector<std::string> draws;
    for (const auto& call : recorder.calls) if (call.name == "draw") draws.push_back(call.detail);
    check(draws.size() == first.size(), "Incorrect NullRhi draw count");
    for (auto i : input.nodes) check(draws[i] == std::to_string(first[i] + 1), "Incorrect NullRhi draw order");
}

void topology() {
    ExecutableRenderFeatureRegistry features;
    const auto add = [&](std::string id, Event event) {
        features.registerFactory({id, 1, {}, {}}, [=] { return std::make_unique<Probe>(id, event); });
    };
    add("unused", Event::AfterPostProcess);
    add("shade", Event::BeforePostProcess);
    add("left", Event::BeforeTransparents);
    add("right", Event::BeforeTransparents);
    add("depth", Event::BeforeShadows);
    add("inspect", Event::AfterGbuffer);
    auto pipeline = composeRenderPipeline([] { return std::make_unique<Scene>(); }, features,
        {"scene", {"right", "left", "depth", "shade", "inspect", "unused"}});
    rhi::NullRhi backend;
    RenderContext context;
    context.rhi = &backend;
    pipeline->onLoad(context);
    pipeline->updateFrame({});
    RenderGraph graph;
    SceneGraphResources res{graph.addResource("color"), graph.addResource("depth"),
                            graph.addResource("normal"), graph.addResource("shadow")};
    pipeline->registerPasses(graph, res, context);
    const auto compile = [&] {
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        return graph.snapshot();
    };
    const auto plan = compile();
    const std::vector<std::string> names{"depth", "scene", "inspect", "left", "right", "shade", "unused"};
    check(plan.passes.size() == names.size(), "Lost a declaration");
    for (Id id = 0; id < names.size(); ++id)
        check(plan.passes[id].name == names[id] && plan.executionOrder.at(id) == id,
              "Ready passes must follow events, then registration order");
    using Edge = RenderGraphSnapshot::Dependency;
    check(plan.edges.size() == 2 && plan.edges[0].kind == Edge::ReadAfterWrite &&
          plan.edges[0].from == 0 && plan.edges[0].to == 1 && plan.edges[0].resource == res.shadow &&
          plan.edges[1].kind == Edge::ReadAfterWrite && plan.edges[1].from == 1 && plan.edges[1].to == 5 &&
          plan.edges[1].resource == res.color, "Only real reads should connect these phases");
    std::vector<Id> ready;
    for (Id id : plan.executionOrder) {
        if (graph.passes()[id].parallelRecording &&
            std::none_of(plan.edges.begin(), plan.edges.end(), [=](const auto& edge) { return edge.to == id; }))
            ready.push_back(id);
    }
    check(ready == std::vector<Id>{0, 2, 3, 4, 6}, "Independent work across events must stay schedulable");
    graph.markOutput(res.normal);
    check(compile().executionOrder == std::vector<Id>{0, 1, 5}, "Event hints must not keep dead work alive");
    graph.dependsOn(0, 4);
    check(compile().executionOrder == std::vector<Id>{4, 0, 1, 5}, "Dependencies must override event hints");
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder);
    check(std::count_if(recorder.calls.begin(), recorder.calls.end(), [](const auto& call) {
        return call.name == "draw";
    }) == 4, "NullRhi recorded a culled pass or missed a live pass");
    graph.dependsOn(4, 5);
    std::string error;
    check(!graph.compile(error) && error.find("cycle") != std::string::npos && graph.executionOrder().empty(),
          "A real cycle must fail without a partial plan");
    pipeline->onUnload(context);
}
} // namespace

int main() try {
    topology();
    mixedEvents();
    azurerender::test::forEachFourNodeGraph(checkPassOrder);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

#include "runtime/GameRuntime.hpp"
#include "runtime/SessionCalendar.hpp"
#include "runtime/camera/CameraService.hpp"
#include "runtime/physics/PhysicsService.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace azurerender;
using Trace = std::vector<std::string>;
constexpr double tick = 1.0 / 60.0;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template<class Exception, class Operation>
void rejects(Operation operation) {
    try {
        operation();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error("Expected rejection");
}

nlohmann::json oneSystem() {
    return {{"schemaVersion", 1}, {"input", nlohmann::json::object()},
            {"systems", nlohmann::json::array({{{"id", "probe"}}})}};
}

// A system can sample empty inputs and draw an authored scene without a
// controller, a simulation, a calendar pin or a target selection.
struct FlatSystem final : IRuntimeSystem {
    void fixedStep(RuntimeSystemContext& context) override {
        require(!context.physics.find(), "The system context mounted physics");
        const std::array<float,3> zero{};
        require(context.physics.velocity(1) == zero && context.physics.actualVelocity(1) == zero &&
                context.physics.groundVelocity(1) == zero, "A missing simulation supplied motion");
        require(context.services().size() == 0, "Read-only sampling changed the service set");
    }
};

void emptySession() {
    RuntimeLifecycle runtime;
    runtime.start();
    SystemRegistry systems;
    systems.add("probe", [](const auto&) { return std::make_unique<FlatSystem>(); });
    GameRuntime game(runtime, systems, oneSystem());
    require(game.services().size() == 0, "Construction installed services");
    game.useSystemDateTime();
    game.deactivateCamera();
    game.cameraInput(1, 1, 1);
    game.setReferenceViews({});
    game.setEventHandler({});
    game.setInteractionHandler({});
    game.setInteractionPolicy({});
    game.physicsEvents({});
    game.advance(tick * 2.5);
    require(game.steps() == 2 && !game.interactionTarget() && !game.renderCamera().view &&
            !game.hasCamera() && game.cameraYaw() == 0 && game.motions().empty() &&
            !game.localDateTimePinned() && game.localDateTime().size() == 14,
            "Unexpected empty-session state");
    rejects<std::invalid_argument>([&] { game.pinLocalDateTime("20230229000000"); });
    rejects<std::logic_error>([&] { game.services().get<SessionCalendar>(); });
    require(!game.services().unmount<SessionCalendar>() && game.services().size() == 0,
            "An absent service was published");
}

template<int Id>
struct Probe final : IRuntimeService {
    Trace& trace;
    explicit Probe(Trace& events) : trace(events) {}
    void onMount(RuntimeLifecycle&) override { trace.push_back("mount" + std::to_string(Id)); }
    void onSceneChanged(RuntimeLifecycle&) override { trace.push_back("scene" + std::to_string(Id)); }
    void onStepBegin(RuntimeLifecycle&, double dt) override {
        require(dt == tick, "Service received a variable step");
        trace.push_back("begin" + std::to_string(Id));
    }
    void onSystemsBegin(RuntimeLifecycle&) override { trace.push_back("systems" + std::to_string(Id)); }
    void onStepEnd(RuntimeLifecycle&, double) override { trace.push_back("end" + std::to_string(Id)); }
    void onUnmount(RuntimeLifecycle&) noexcept override { trace.push_back("stop" + std::to_string(Id)); }
};

struct Fails final : IRuntimeService {
    unsigned& stops;
    bool late;
    Fails(unsigned& count, bool scene) : stops(count), late(scene) {}
    void onMount(RuntimeLifecycle&) override {
        if (!late) throw std::runtime_error("Rejected on mount");
    }
    void onSceneChanged(RuntimeLifecycle&) override { throw std::runtime_error("Rejected on scene publication"); }
    void onUnmount(RuntimeLifecycle&) noexcept override { ++stops; }
};

struct OrderedSystem final : IRuntimeSystem {
    Trace& trace;
    explicit OrderedSystem(Trace& events) : trace(events) {}
    void initialize(RuntimeSystemContext& context) override { context.services().mount<Probe<1>>(trace); }
    void sceneChanged(RuntimeSystemContext&) override { trace.emplace_back("scene"); }
    void fixedStep(RuntimeSystemContext&) override { trace.emplace_back("step"); }
    void shutdown(RuntimeSystemContext& context) noexcept override {
        trace.emplace_back(context.services().find<Probe<1>>() ? "shutdown" : "service lost");
    }
};

void ordering() {
    Trace trace;
    unsigned stops = 0;
    RuntimeLifecycle runtime;
    runtime.start();
    SystemRegistry systems;
    systems.add("probe", [&](const auto&) { return std::make_unique<OrderedSystem>(trace); });
    {
        GameRuntime game(runtime, systems, oneSystem());
        auto& services = game.services();
        const auto* first = services.find<Probe<1>>();
        rejects<std::logic_error>([&] { services.mount<Probe<1>>(trace); });
        rejects<std::runtime_error>([&] { services.mount<Fails>(stops, false); });
        require(services.size() == 1 && stops == 1, "A failed mount leaked a slot");
        game.setBeforeStep([&](double) {
            trace.emplace_back("input");
            rejects<std::logic_error>([&] { services.unmount<Probe<1>>(); });
            rejects<std::logic_error>([&] { game.advance(tick); });
            if (!services.find<Probe<2>>()) services.mount<Probe<2>>(trace);
        });
        game.advance(tick);
        require(first == &services.get<Probe<1>>() && trace == Trace{
            "mount1", "scene1", "scene", "begin1", "input", "mount2", "scene2",
            "systems1", "systems2", "step", "end1", "end2"}, "Startup or late binding order changed");
        rejects<std::runtime_error>([&] { services.mount<Fails>(stops, true); });
        require(!services.find<Fails>() && stops == 2, "A failed late binding survived");
        trace.clear();
        runtime.pause();
        game.advance(tick);
        require(trace.empty(), "Pause advanced services");
        runtime.step();
        game.advance(3 * tick);
        require(trace == Trace{"begin1", "begin2", "input", "systems1", "systems2", "step", "end1", "end2"},
                "A single step dispatched the wrong phases");
        trace.clear();
        runtime.resume();
        runtime.defer([&](auto&) { runtime.replaceScene(SceneDocument{}); });
        game.advance(tick);
        require(trace == Trace{"scene1", "scene2", "scene"}, "A cancelled frame ran simulation callbacks");
        trace.clear();
        runtime.replaceScene(SceneDocument{});
        services.mount<Probe<3>>(trace);
        require(trace == Trace{"mount3"}, "A service saw a pending scene before publication");
        game.advance(0);
        require(trace == Trace{"mount3", "scene1", "scene2", "scene3", "scene"},
                "A late service should see a scene change exactly once");
        require(services.unmount<Probe<3>>() && trace.back() == "stop3", "Explicit teardown failed");
        trace.clear();
    }
    require(trace == Trace{"shutdown", "stop2", "stop1"}, "Shutdown must release services last, in reverse order");
}

struct GrowingService final : IRuntimeService {
    RuntimeServiceRegistry& services;
    Trace& trace;
    GrowingService(RuntimeServiceRegistry& registry, Trace& events) : services(registry), trace(events) {}
    void onStepBegin(RuntimeLifecycle&, double) override {
        if (!services.find<Probe<4>>()) services.mount<Probe<4>>(trace);
        trace.emplace_back("grew");
    }
};

struct RecursiveBinding final : IRuntimeService {
    RuntimeServiceRegistry& services;
    explicit RecursiveBinding(RuntimeServiceRegistry& registry) : services(registry) {}
    void onMount(RuntimeLifecycle&) override { services.ensure<SessionCalendar>(); }
};

void mutationDuringNotification() {
    Trace trace;
    RuntimeLifecycle runtime;
    runtime.start();
    GameRuntime game(runtime);
    auto& services = game.services();
    rejects<std::logic_error>([&] { services.mount<RecursiveBinding>(services); });
    require(services.size() == 0, "Recursive attachment published a partial service");
    services.mount<GrowingService>(services, trace);
    services.mount<Probe<5>>(trace);
    game.advance(tick);
    require(trace == Trace{"mount5", "scene5", "mount4", "scene4", "grew", "begin5",
            "systems5", "systems4", "end5", "end4"},
            "A service installed during notification must participate from the next phase");
    trace.clear();
    game.advance(tick);
    require(trace == Trace{"grew", "begin5", "begin4", "systems5", "systems4", "end5", "end4"},
            "A late binding did not receive subsequent steps");
}

void isolationAndSceneChanges() {
    RuntimeLifecycle runtime, other;
    SceneDocument scene;
    for (const auto* name : {"cursor", "button"}) {
        SceneNode node;
        node.id = name;
        scene.nodes.push_back(node);
    }
    runtime.loadScene(scene);
    runtime.start();
    other.start();
    GameRuntime game(runtime), second(other);
    game.advance(tick);
    game.pinLocalDateTime("20240229112233");
    rejects<std::invalid_argument>([&] { game.pinLocalDateTime("21000229112233"); });
    require(game.localDateTime() == "20240229112233" && !second.localDateTimePinned(),
            "Calendar state escaped this session");
    const auto cursor = runtime.entity("cursor"), button = runtime.entity("button");
    runtime.world().addComponent(button, game::Interactable{});
    game.input().bind("click", 69);
    game.input().activate("click");
    unsigned clicks = 0;
    game.setInteractionHandler([&](const auto& target) {
        require(target.target == button, "Unexpected target");
        ++clicks;
        game.setInteractionHandler({});
        require(target.target == button, "Removing the listener invalidated its event");
    });
    game.selectInteraction(cursor, "click");
    game.selectInteraction(cursor, "click");
    require(game.interactionTarget() && clicks == 1 && !game.services().find<PhysicsService>(),
            "UI interaction should not install a simulation");
    game.activateCamera(game::ThirdPersonCamera{}, {1, 2, 3});
    require(game.hasCamera() && game.renderCamera().view && game.services().size() == 3,
            "An orbit requested an unrelated service");
    game.cameraInput(80, 5, 1);
    runtime.replaceScene(scene);
    game.advance(tick);
    require(game.cameraYaw() == 0 && !game.hasCamera() && !game.interactionTarget() && game.localDateTime() == "20240229112233",
            "Session and level state have different lifetimes");
    require(game.services().unmount<SessionCalendar>() && !game.localDateTimePinned() &&
            !game.services().unmount<SessionCalendar>() && second.services().size() == 0,
            "Unmount leaked across sessions");
}

void simulationDemand() {
    SceneDocument scene;
    SceneNode node;
    node.id = "surface";
    scene.nodes.push_back(node);
    RuntimeLifecycle runtime;
    runtime.loadScene(scene);
    runtime.start();
    GameRuntime game(runtime);
    game.advance(tick);
    auto& physics = game.physics();
    const auto id = runtime.entity(node.id);
    physics.validateScene(runtime);
    physics.prepareSceneQueries(runtime);
    const std::array<float,3> from{0, 3, 0}, ray{0, -6, 0};
    require(physics.step(runtime, static_cast<float>(tick), {}).empty() && !physics.backendActive() &&
            !physics.contains(id) && !physics.grounded(id) && !physics.movement(id) &&
            physics.constraintCount() == 0 && !physics.hingeAngle(id) &&
            !physics.raycast(from, ray) && !physics.sphereSweep(from, ray, .1F) &&
            !physics.staticFloorHeight(from, 4, .1F) &&
            !physics.staticSurfaceCrossingEdges({from, ray}, {{{0,1}}}, -4, 4, 0, 1),
            "An empty scene allocated or reported a simulation");
    rejects<std::invalid_argument>([&] { physics.step(runtime, 0, {}); });
    rejects<std::invalid_argument>([&] { physics.sphereSweep(from, ray, 0); });
    runtime.world().addComponent(id, game::RigidBody{});
    physics.validateScene(runtime);
    require(!physics.backendActive(), "Validation allocated the simulation backend");
    physics.prepareSceneQueries(runtime);
    require(physics.backendActive() && physics.raycast(from, ray) && physics.contains(id),
            "Late bodies require a queryable backend in the same revision");
    game.move(id, {1, 2});
    game.stageMotion(id, {3, 4});
    require(game.motions().at(id).x == 1, "Staged motion overrode explicit input");
    unsigned notifications = 0;
    game.setEventHandler([&](const PhysicsEvent& event) {
        ++notifications;
        game.setEventHandler({});
        game.physicsEvents({});
        require(event.entered, "A callback invalidated its own physics event");
    });
    game.physicsEvents({{id, id, true}, {id, id, false}});
    game.services().get<PhysicsService>().onStepEnd(runtime, tick);
    require(notifications == 1, "Removing the contact handler must suppress subsequent events");
    runtime.replaceScene(scene);
    game.advance(0);
    require(!physics.backendActive() && !physics.contains(id) && game.motions().empty(),
            "Scene transition retained stale bodies or commands");
    require(game.services().unmount<PhysicsService>() && game.services().size() == 0,
            "Unloading physics left a session slot");
}
} // namespace

int main() try {
    emptySession();
    ordering();
    mutationDuringNotification();
    isolationAndSceneChanges();
    simulationDemand();
    std::cout << "Runtime service lifetime, ordering, isolation and simulation demand passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

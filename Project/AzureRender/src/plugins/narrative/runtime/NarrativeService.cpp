#include "NarrativeService.hpp"
#include "NarrativeSlot.hpp"
#include "narrative/CheckpointFormat.hpp"
#include "runtime/RuntimeLifecycle.hpp"

#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

std::shared_ptr<const NarrativeProgram> compile(const Json& data) {
    auto catalog = data.contains("narrativeCommands")
        ? std::make_shared<const NarrativeCommandRegistry>(data.at("narrativeCommands"))
        : std::make_shared<const NarrativeCommandRegistry>();
    return std::make_shared<const NarrativeProgram>(data.at("story"),std::move(catalog));
}

NarrativeSlot slot(const SceneServiceCall& call,const GameplayBridge& game,const Json& request) {
    return {call.runtime.nodeId(call.receiver.entity),game.player().program().id(),
            request.at("slot").get<std::string>()};
}
} // namespace

NarrativeService::NarrativeService(std::shared_ptr<const PresentationBindings> bindings,
                                   std::shared_ptr<const ImmediateHandlers> handlers)
    : bindings_(std::move(bindings)), handlers_(std::move(handlers)) {
    if (!bindings_ || !handlers_) throw std::invalid_argument("Expected director bindings");
}

void NarrativeService::open(const SceneServiceCall& call,const Json& request) {
    if (!call.readTables && !request.contains("tables"))
        throw std::invalid_argument("The director requires a data source");
    const auto data = request.contains("tables") ? request.at("tables") : call.readTables();
    const auto& config = data.at("narrativeStage");
    auto program = compile(data);
    auto stage = bindings_->stage(config,frame_);
    validateStage(*program,*stage);
    auto skin = bindings_->skin(config.at("skin"),frame_);
    const auto preview = data.at("story").value("preview",Json::object());
    const auto start = request.value("start",preview.value("node",""));
    const auto seconds = request.contains("start") ? 0. : preview.value("seconds",0.);
    auto candidate = std::make_unique<Playback>(Playback{
        GameplayBridge(std::move(program),data.value("narrativeGameplay",Json{{"version",1}}),
                       *handlers_,start,seconds),
        std::move(stage),std::move(skin)});
    for (const auto& [id,module] : candidate->game.bindings().modules())
        if (!call.runtime.world().valid(call.runtime.entity(module.node)))
            throw std::invalid_argument("Missing gameplay node " + module.node + " for " + id);
    playback_.swap(candidate);
}

void NarrativeService::step(const SceneServiceCall&,const Json& request) {
    auto& state = *playback_;
    auto choice = request.value("choice","");
    if (request.value("select",false)) choice = state.skin->selected();
    state.game.step({request.value("seconds",0.),request.value("next",false),std::move(choice)});
}

void NarrativeService::save(const SceneServiceCall& call,const Json& request) {
    if (!call.saves) throw std::logic_error("No save store");
    slot(call,playback_->game,request).write(*call.saves,playback_->game.save());
}

void NarrativeService::load(const SceneServiceCall& call,const Json& request) {
    if (!call.saves) throw std::logic_error("No save store");
    const auto snapshot = slot(call,playback_->game,request).read(*call.saves);
    if (snapshot.is_null()) return;
    if (snapshot.contains("frames")) {
        // Pure executor checkpoints have no queued deliveries or suspended modules.
        playback_->game.restore({{"version",checkpoint::GameplayVersion},{"story",snapshot},{"signals",Json::array()},
                                 {"invocations",Json::array()},{"work",Json::array()}});
    } else playback_->game.restore(snapshot);
}

void NarrativeService::refresh(const SceneServiceCall& call) {
    PresentationFrame::Scope frame(frame_,call);
    const auto& state = *playback_;
    present(state.game.player(),*state.stage,*state.skin);
}

Json NarrativeService::call(const SceneServiceCall& call,const std::string& operation,const Json& request) {
    static const std::map<std::string,Method> methods{
        {"open",&NarrativeService::open},{"step",&NarrativeService::step},
        {"save",&NarrativeService::save},{"load",&NarrativeService::load}};
    if (call.caller.entity!=call.receiver.entity || call.caller.generation!=call.receiver.generation)
        throw std::invalid_argument("Only the scene director can control playback");
    const auto method = methods.find(operation);
    if (method==methods.end() || !request.is_object())
        throw std::invalid_argument("Invalid narrative operation " + operation);
    if (!playback_ && method->second!=&NarrativeService::open)
        throw std::logic_error("Open the narrative before playback");
    PresentationFrame::Scope frame(frame_,call);
    (this->*method->second)(call,request);
    const auto& state = *playback_;
    const auto& player = state.game.player();
    present(player,*state.stage,*state.skin);
    Json status = {{"node",player.current().id},{"time",player.cursor().seconds},
            {"waiting",player.request().has_value()},{"finished",player.finished()},
            {"depth",player.depth()}};
    if (request.value("inspect",false)) {
        status["variables"] = player.blackboard().values();
        status["result"] = player.result();
        status["payload"] = player.cursor().payload;
    }
    return status;
}
} // namespace azurerender::narrative

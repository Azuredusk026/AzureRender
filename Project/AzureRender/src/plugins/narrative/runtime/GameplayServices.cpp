#include "GameplayServices.hpp"
#include "NarrativeService.hpp"
#include "runtime/RuntimeLifecycle.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

struct Operation {
    using Callback = Json(*)(GameplayBridge&,const std::string&,const Json&);
    std::vector<std::string> keys;
    Callback run;
    bool redraw = false;
};
using Operations = std::map<std::string,Operation>;

class ModuleService final : public ISceneService {
public:
    ModuleService(const std::shared_ptr<NarrativeService>& director,const Operations& methods)
        : director_(director), methods_(methods) {}

    Json call(const SceneServiceCall& ctx,const std::string& name,const Json& args) override {
        auto owner = director_.lock();
        auto& world = ctx.runtime.world();
        if (!owner || !world.valid(ctx.receiver) || !world.valid(ctx.caller))
            throw std::logic_error("Inactive gameplay endpoint");
        const auto it = methods_.find(name);
        if (it==methods_.end() || !args.is_object())
            throw std::invalid_argument("Unknown gameplay operation " + name);
        const auto& op = it->second;
        for (const auto& [key,value] : args.items())
            if (std::find(op.keys.begin(),op.keys.end(),key)==op.keys.end())
                throw std::invalid_argument("Unexpected gameplay argument " + key);

        // Script start order is unspecified. Polling before the director has
        // opened is safe. Mutations must never silently disappear on startup.
        auto* game = owner->active();
        if (!game && name=="poll") return {{"ready",false},{"active",false}};
        if (!game) throw std::logic_error("Director not ready");
        const auto& module = game->bindings().caller(ctx.runtime.nodeId(ctx.caller.entity));
        auto reply = op.run(*game,module.id,args);
        if (op.redraw) owner->refresh(ctx);
        return reply;
    }
private:
    std::weak_ptr<NarrativeService> director_;
    const Operations& methods_;
};

Json poll(GameplayBridge& game,const std::string& id,const Json&) {
    auto work = game.poll(id);
    work["ready"] = true;
    return work;
}

Json take(GameplayBridge& game,const std::string& id,const Json&) {
    const auto item = game.takeInvocation(id);
    if (!item) return {{"active",false}};
    const auto& schema = game.player().program().catalog().at(item->topic);
    return {{"active",true},{"type",item->topic},{"handler",schema.handler},
            {"input",item->source},{"params",item->fields}};
}

Json progress(GameplayBridge& game,const std::string& id,const Json& args) {
    game.progress(id,args.at("ticket").get<std::string>(),args.at("state"));
    return {{"ok",true}};
}

Json complete(GameplayBridge& game,const std::string& id,const Json& args) {
    game.complete(id,args.at("ticket").get<std::string>(),
                  {args.at("output").get<std::string>(),args.value("fields",Json::object()),
                   args.value("writes",Json::object())});
    return {{"ok",true},{"node",game.player().current().id}};
}

Json readBoard(GameplayBridge& game,const std::string& id,const Json& args) {
    if (args.contains("key")) return {{"value",game.read(id,args.at("key").get<std::string>())}};
    return {{"values",game.values(id)}};
}

Json writeBoard(GameplayBridge& game,const std::string& id,const Json& args) {
    game.write(id,args.at("values"));
    return {{"ok",true}};
}

Json publish(GameplayBridge& game,const std::string& id,const Json& args) {
    game.publish(id,args.at("topic").get<std::string>(),args.value("fields",Json::object()));
    return {{"ok",true}};
}

Json receive(GameplayBridge& game,const std::string& id,const Json&) {
    const auto signal = game.receive(id);
    if (!signal) return {{"active",false}};
    return {{"active",true},{"topic",signal->topic},{"source",signal->source},{"fields",signal->fields}};
}
} // namespace

SceneEndpoints gameplayServices(const std::shared_ptr<NarrativeService>& director) {
    static const Operations work{
        {"poll",{{},poll}},{"take",{{},take}},{"progress",{{"ticket","state"},progress}},
        {"complete",{{"ticket","output","fields","writes"},complete,true}}};
    static const Operations board{
        {"read",{{"key"},readBoard}},{"write",{{"values"},writeBoard,true}}};
    static const Operations events{
        {"publish",{{"topic","fields"},publish}},{"next",{{},receive}}};
    return {{"gameplay",std::make_shared<ModuleService>(director,work)},
            {"blackboard",std::make_shared<ModuleService>(director,board)},
            {"signals",std::make_shared<ModuleService>(director,events)}};
}

} // namespace azurerender::narrative

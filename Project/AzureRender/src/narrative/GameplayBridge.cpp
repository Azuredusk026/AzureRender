#include "GameplayBridge.hpp"

#include <atomic>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
std::string nextTicket() {
    // Never serialize an authority token. Even loading the same slot twice
    // into two directors must issue distinct tickets for the same frame.
    static std::atomic<std::uint64_t> serial{1};
    return std::to_string(serial.fetch_add(1,std::memory_order_relaxed));
}

std::optional<gameplay::Signal> take(gameplay::SignalBus& bus,const std::string& recipient) {
    const auto* row = bus.front(recipient);
    if (!row) return {};
    auto copy = *row;
    bus.acknowledge(recipient);
    return copy;
}
} // namespace

GameplayBridge::GameplayBridge(std::shared_ptr<const NarrativeProgram> program,const Json& manifest,
                               ImmediateHandlers handlers,const std::string& start,double seconds)
    : player_(std::move(program),start),
      bindings_(std::make_shared<const GameplayBindings>(player_.program(),manifest,std::move(handlers))),
      signals_(bindings_->signals()),calls_(bindings_->calls()) {
    player_.tick(seconds);
    drain();
}

const GameplayBridge::Json& GameplayBridge::read(const std::string& module,const std::string& key) const {
    if (!bindings_->module(module).reads.count(key))
        throw std::invalid_argument("Module " + module + " cannot read " + key);
    return blackboard().read(key);
}

GameplayBridge::Json GameplayBridge::values(const std::string& module) const {
    auto data = Json::object();
    for (const auto& name : bindings_->module(module).reads) data[name] = blackboard().read(name);
    return data;
}

void GameplayBridge::write(const std::string& module,const Json& patch) {
    bindings_->module(module).checkWrites(patch);
    player_.blackboard().write(patch);
}

void GameplayBridge::invoke(const Request& action) {
    const auto& route = bindings_->endpoint(action.schema.handler);
    if (route.native) {
        auto result = route.native(action,player_.blackboard());
        player_.complete(action,result.output,std::move(result.fields),result.writes);
        return;
    }
    // Validate the destination and all entry assignments before making
    // an event visible. A full queue leaves the current call pending.
    auto next = player_;
    next.complete(*next.request(),action.schema.outputs.front().id,Json::object());
    if (!route.signal.empty())
        signals_.publish({route.signal,GameplayBindings::director,action.parameters});
    else calls_.publish({action.schema.id,action.input,action.parameters});
    player_ = std::move(next);
}

GameplayBridge::Suspension GameplayBridge::suspend(const Request& action) const {
    const auto& id = bindings_->endpoint(action.schema.handler).module;
    return {id,nextTicket(),bindings_->module(id).state.defaults(),{}};
}

void GameplayBridge::drain() {
    // One finite work quantum. Long batches of coincident commands carry
    // over to the next tick. A script never monopolizes the game thread.
    for (unsigned n=0; n<64; ++n) {
        const auto action = player_.request();
        if (!action) return;
        if (action->schema.execution == Execution::Invoke) {
            invoke(*action);
            continue;
        }
        const auto it = pending_.find(action->activation);
        if (it == pending_.end()) {
            pending_.emplace(action->activation,suspend(*action));
            return;
        }
        if (!it->second.reply) return;
        const auto& reply = *it->second.reply;
        player_.complete(*action,reply.output,reply.fields,reply.writes);
        pending_.erase(it);
    }
    // An await reached exactly on the boundary still needs a recoverable ticket.
    const auto call = player_.request();
    if (call && call->schema.execution == Execution::Await && !pending_.count(call->activation))
        pending_.emplace(call->activation,suspend(*call));
}

bool GameplayBridge::dispatchSignal() {
    const auto* signal = signals_.front(GameplayBindings::director);
    if (!signal || !player_.canInterrupt()) return false;
    const auto& target = bindings_->entries().at(signal->topic);
    player_.interrupt(target.node,{{"topic",signal->topic},{"source",signal->source},
                                  {"fields",signal->fields}},target.input);
    signals_.acknowledge(GameplayBindings::director);
    return true;
}

void GameplayBridge::step(const PlayerInput& input) {
    const bool interrupted = dispatchSignal();
    player_.tick(input.seconds);
    drain();
    // Input that opened an interruption must not also skip its first line.
    if (interrupted || !player_.canAdvance()) return;
    if (!input.choice.empty() || (input.advance && player_.options().empty())) {
        player_.advance(input.choice);
        drain();
    }
}

GameplayBridge::Json GameplayBridge::poll(const std::string& module) const {
    bindings_->module(module);
    const auto& cursor = player_.cursor();
    const auto it = pending_.find(cursor.activation);
    if (it == pending_.end() || it->second.module != module || it->second.reply)
        return {{"active",false}};
    const auto request = *player_.request();
    return {{"active",true},{"ticket",it->second.ticket},{"type",request.schema.id},
            {"handler",request.schema.handler},{"input",request.input},{"params",request.parameters},
            {"payload",cursor.payload},{"state",it->second.state}};
}

std::size_t GameplayBridge::locate(const std::string& module,const std::string& ticket) const {
    for (std::size_t i=0; i<player_.depth(); ++i) {
        const auto it = pending_.find(player_.cursor(i).activation);
        if (it != pending_.end() && it->second.module == module && it->second.ticket == ticket && !it->second.reply)
            return i;
    }
    throw std::invalid_argument("Stale, completed or foreign gameplay request");
}

void GameplayBridge::progress(const std::string& module,const std::string& ticket,Json state) {
    const auto index = locate(module,ticket);
    bindings_->module(module).state.validate(state);
    pending_.at(player_.cursor(index).activation).state = std::move(state);
}

void GameplayBridge::validate(const NarrativeExecutor& player,const Request& action,const CommandResult& reply) {
    action.schema.output(reply.output);
    action.schema.results.validate(reply.fields);
    auto board = player.blackboard();
    board.write(reply.writes);
}

void GameplayBridge::complete(const std::string& module,const std::string& ticket,CommandResult reply) {
    const auto index = locate(module,ticket);
    const auto request = *player_.request(index);
    bindings_->module(module).checkWrites(reply.writes);
    if (index+1 < player_.depth()) {
        validate(player_,request,reply);
        pending_.at(request.activation).reply = std::move(reply);
        return;
    }
    player_.complete(request,reply.output,std::move(reply.fields),reply.writes);
    pending_.erase(request.activation);
    drain();
}

void GameplayBridge::publish(const std::string& module,const std::string& topic,Json fields) {
    if (!bindings_->module(module).publish.count(topic))
        throw std::invalid_argument("Module cannot publish " + topic);
    signals_.publish({topic,module,std::move(fields)});
}

std::optional<gameplay::Signal> GameplayBridge::takeInvocation(const std::string& module) {
    return take(calls_,bindings_->module(module).id);
}

std::optional<gameplay::Signal> GameplayBridge::receive(const std::string& module) {
    return take(signals_,bindings_->module(module).id);
}
} // namespace azurerender::narrative

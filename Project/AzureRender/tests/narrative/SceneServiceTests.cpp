#include "runtime/SceneServices.hpp"
#include "scripting/ScriptBindingHost.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
void check(bool ok, const char* text) { if (!ok) throw std::runtime_error(text); }
template<class F> void reject(F f, const char* text) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error(text);
}

struct Echo final : ISceneService {
    Json call(const SceneServiceCall& call, const std::string& operation, const Json& data) override {
        check(operation=="echo","Operation");
        check(call.runtime.nodeId(call.caller.entity)=="writer","Caller was spoofed");
        check(call.runtime.nodeId(call.receiver.entity)=="listener","Receiver was spoofed");
        ++calls;
        return {{"response",data},{"origin",call.readTables().at("key")}};
    }
    int calls = 0;
};

void exercise() {
    RuntimeLifecycle runtime;
    SceneDocument scene;
    for (const auto* name : {"writer","listener"}) {
        SceneNode node;
        node.id = name;
        scene.nodes.push_back(std::move(node));
    }
    runtime.loadScene(scene);
    runtime.start();
    GameRuntime game(runtime);
    ScriptBindingHost host(runtime,game);
    auto receiver = host.object("listener"), writer = host.object("writer");
    auto echo = std::make_shared<Echo>();
    std::weak_ptr<Echo> lease = echo;
    SceneServices services;
    const auto retired=services.provide("mail",echo);
    services.remove(retired);
    services.provide("mail",echo);
    services.remove(retired);
    check(services.get("mail")==echo,"Retired service unmounted its replacement");
    reject([&]{services.provide("mail",echo);},"Overwrote a live channel");
    runtime.world().addComponent(receiver.identity.entity,std::move(services));
    const Json request = {{"key","ok"},{"nested",{{"i",3},{"b",true},{"list",Json::array({7,2})}}}};
    const auto invoke = [&](const ScriptObject& object, const Json& input) {
        return host.invoke(object,"service",Json::array({"mail","echo",input}));
    };
    reject([&]{invoke(receiver,request);},"Service outside callback");
    host.beginCallback(true);
    reject([&]{invoke(receiver,request);},"Initialization mutated service");
    host.endCallback(false);
    host.beginUpdate(writer,[]{return Json{{"key",12}};});
    reject([&]{invoke(writer,request);},"Service on a different entity");
    reject([&]{invoke(receiver,Json::array());},"Array as record");
    reject([&]{invoke(receiver,Json{{"bad",nullptr}});},"Nested null");
    reject([&]{invoke(receiver,Json{{"",true}});},"Empty record key");
    reject([&]{validateScriptValue(request);},"Expanded legacy dense-array binding");
    check(echo->calls==0,"Invalid arguments reached service");
    auto reply=invoke(receiver,request);
    check(reply.at("origin")==12 && reply.at("response")==request && echo->calls==1,"Record round trip");
    host.endCallback(true);
    echo.reset();
    runtime.replaceScene(scene);
    check(lease.expired(),"Scene leaked service");
    host.beginUpdate(host.object("writer"));
    reject([&]{invoke(receiver,request);},"Old receiver after scene reload");
    reject([&]{invoke(host.object("listener"),request);},"Leaked service after scene reload");
    host.endCallback(true);
}
}

int main() try {
    exercise();
    std::cout << "Service scoping, typed records, lifecycle and caller identity passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}

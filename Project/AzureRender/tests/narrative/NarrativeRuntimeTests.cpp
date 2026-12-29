#include "plugins/narrative/runtime/NarrativeRuntime.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/SystemRegistry.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using namespace azurerender::narrative;
using Json = nlohmann::json;

void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

template<class F> void reject(F action, const char* why) {
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(why);
}

struct Projection final : IStageAdapter {
    std::string& node;
    explicit Projection(std::string& current) : node(current) {}
    void validate(const StageAction&) const override {}
    void apply(const StageSample& sample) override { node=sample.node; }
};

struct Caption final : IPresentationSkin {
    std::string& value;
    explicit Caption(std::string& current) : value(current) {}
    void show(const DialoguePage& page) override { value=page.text; }
};

struct Foreign final : ISceneService {
    Json call(const SceneServiceCall&,const std::string&,const Json&) override { return Json::object(); }
};

Json data() {
    return Json::parse(R"({
        "story":{"storyVersion":2,"id":"air","revision":1,"variables":{},"start":"a","nodes":[
            {"id":"a","text":"Hello","duration":1,"next":"b"},
            {"id":"b","text":"End","duration":1,"ending":true}]},
        "narrativeStage":{"adapter":"probe","skin":{"type":"caption"}}
    })");
}

void exercise() {
    RuntimeLifecycle runtime;
    SceneDocument scene;
    for (const auto* id : {"a","b"}) scene.nodes.emplace_back().id=id;
    runtime.loadScene(scene);
    runtime.start();
    auto& world=runtime.world();
    const auto a=world.handle(runtime.entity("a")), b=world.handle(runtime.entity("b"));
    const auto config=Json::parse(R"({
      "schemaVersion":1,"input":{},
      "systems":[{"id":"narrative","config":{"nodes":["a","b","unloaded"]}}]
    })");
    PresentationBindings bindings;
    std::string stage,caption;
    bindings.addStage("probe",[&](const auto&,auto&){ return std::make_unique<Projection>(stage); });
    bindings.addSkin("caption",[&](const auto&,auto&){ return std::make_unique<Caption>(caption); });
    reject([&]{bindings.addSkin("caption",[&](const auto&,auto&){return std::make_unique<Caption>(caption);});},
           "Duplicate skin registration");
    SystemRegistry registry;
    reject([&]{GameRuntime invalid(runtime,registry,config);},"Unregistered project system");
    registerRuntime(registry,std::move(bindings));
    auto foreign=std::make_shared<Foreign>();
    world.addComponent(b.entity,SceneServices{});
    const auto collision=world.tryGet<SceneServices>(b.entity)->provide("narrative",foreign);
    {
        GameRuntime game(runtime,registry,config);
        reject([&]{game.advance(.01);},"Scene service collision ignored");
        check(!world.tryGet<SceneServices>(a.entity),"Partial director registration");
        check(world.tryGet<SceneServices>(b.entity)->get("narrative")==foreign,"Overwrote a foreign channel");
    }
    auto& prior=*world.tryGet<SceneServices>(b.entity);
    prior.remove(collision);
    prior.provide("other",foreign);
    std::weak_ptr<ISceneService> link;
    {
        GameRuntime game(runtime,registry,config);
        game.advance(1./60);
        const auto first=world.tryGet<SceneServices>(a.entity)->get("narrative");
        const auto second=world.tryGet<SceneServices>(b.entity)->get("narrative");
        link=first;
        const std::function<Json()> load=data;
        const SceneServiceCall left{runtime,game,a,a,nullptr,nullptr,nullptr,load};
        const SceneServiceCall right{runtime,game,b,b,nullptr,nullptr,nullptr,load};
        const SceneServiceCall wrong{runtime,game,b,a,nullptr,nullptr,nullptr,load};
        const Json empty=Json::object();
        reject([&]{first->call(wrong,"open",empty);},"Foreign caller controlled a director");
        reject([&]{first->call(left,"step",empty);},"Unopened service");
        first->call(left,"open",empty);
        second->call(right,"open",empty);
        check(stage=="a" && caption=="Hello","Custom bindings not used");
        auto broken=data();
        broken["narrativeStage"]["skin"]["type"]="unknown";
        reject([&]{first->call(left,"open",{{"tables",broken}});},"Unknown skin accepted");
        const auto next=first->call(left,"step",{{"next",true}});
        check(next.at("node")=="b" && stage=="b" && caption=="End","Failed open replaced active program");
        check(second->call(right,"step",empty).at("node")=="a","Cross-director state leak");
    }
    check(link.expired() && !world.tryGet<SceneServices>(a.entity),"Shutdown leaked owned directory");
    check(world.tryGet<SceneServices>(b.entity)->get("other")==foreign,"Shutdown removed an unrelated channel");
    reject([&]{world.tryGet<SceneServices>(b.entity)->get("narrative");},"Shutdown leaked a channel");
}
} // namespace

int main() try {
    exercise();
    std::cout<<"Project systems, custom bindings, rollback and independent directors passed\n";
    return 0;
} catch (const std::exception& failure) {
    std::cerr<<failure.what()<<'\n';
    return 1;
}

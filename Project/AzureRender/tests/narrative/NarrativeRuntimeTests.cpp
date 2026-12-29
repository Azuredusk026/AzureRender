#include "plugins/narrative/runtime/NarrativeRuntime.hpp"
#include "narrative/NarrativeExecutor.hpp"
#include "runtime/GameRuntime.hpp"
#include "reflection/Registry.hpp"
#include "runtime/ProjectSaveStore.hpp"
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

void sharedSlots(ISceneService& first, ISceneService& second, SceneServiceCall left, SceneServiceCall right) {
    ProjectSaveStore store;
    left.saves=&store;
    right.saves=&store;
    const Json slot{{"slot","manual"}}, empty=Json::object();
    first.call(left,"save",slot);   // Director a at the second line.
    second.call(right,"save",slot); // Director b at the first line of the same graph.
    first.call(left,"open",empty);
    second.call(right,"step",{{"next",true}});
    check(first.call(left,"load",slot).at("node")=="b","Second director overwrote the first save");
    check(second.call(right,"load",slot).at("node")=="a","First director leaked into second save");
    // Simulate a colliding physical key, a modified program and files
    // written by a newer application. Neither Save nor Load may adopt them.
    const Json identity{{"director","a"},{"program","air"},{"slot","manual"}};
    const auto file="narrative2-"+std::to_string(reflection::stableId(identity.dump()));
    const auto saved=store.read(file);
    check(saved.at("scope")==identity,"Unexpected director identity");
    auto protect=[&](Json invalid) {
        store.write(file,invalid);
        reject([&]{first.call(left,"load",slot);},"Protected checkpoint loaded");
        reject([&]{first.call(left,"save",slot);},"Protected checkpoint overwritten");
        check(store.read(file)==invalid,"Invalid checkpoint mutated by a failed request");
        check(first.call(left,"step",empty).at("node")=="b","Failed restore changed the active cursor");
    };
    for (const auto* field : {"slot","director","program"}) {
        auto other=saved;
        other["scope"][field]="different";
        protect(std::move(other));
    }
    auto renamed=saved;
    renamed["checkpoint"]["story"]["program"]="different";
    protect(std::move(renamed));
    for (const auto* path : {"/version","/checkpoint/version","/checkpoint/story/version"}) {
        auto future=saved;
        future[Json::json_pointer(path)]=99;
        protect(std::move(future));
    }
    auto malformed=saved;
    malformed["checkpoint"]["work"]="unrecognized";
    protect(std::move(malformed));
    store.write(file,saved);
    auto another=data();
    another["story"]["id"]=u8"另一章";
    first.call(left,"open",{{"tables",another}});
    check(first.call(left,"load",slot).at("node")=="a","Unrelated graph loaded a save");
    first.call(left,"save",slot);
    first.call(left,"open",empty);
    check(first.call(left,"load",slot).at("node")=="b","Second graph overwrote the first save");
    reject([&]{first.call(left,"save",{{"slot","../x"}});},"Invalid logical name accepted");

    // Import old project-wide records without consuming them. A different
    // graph must ignore the legacy slot even when it uses the same node IDs.
    const auto legacy=NarrativeExecutor(std::make_shared<NarrativeProgram>(data().at("story"),
                      std::make_shared<NarrativeCommandRegistry>())).save();
    store.write("narrative-legacy",legacy);
    const Json old{{"slot","legacy"}};
    check(first.call(left,"load",old).at("node")=="a","Legacy executor snapshot unreadable");
    first.call(left,"step",{{"next",true}});
    first.call(left,"save",old);
    check(store.read("narrative-legacy")==legacy,"Migration overwrote old slot");
    first.call(left,"open",{{"tables",another}});
    first.call(left,"step",{{"next",true}});
    check(first.call(left,"load",old).at("node")=="b","Loaded a different legacy program");
    first.call(left,"open",empty);
    check(first.call(left,"load",old).at("node")=="b","Imported slot shadowed the scoped save");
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
    const auto prior=[&]() -> SceneServices& { return *world.tryGet<SceneServices>(b.entity); };
    prior().remove(collision);
    // The last of several providers may collide. Every earlier mount
    // must roll back while an existing foreign endpoint survives.
    const auto late=prior().provide("signals",foreign);
    {
        GameRuntime game(runtime,registry,config);
        reject([&]{game.advance(.01);},"Late collision ignored");
        check(!world.tryGet<SceneServices>(a.entity),"Leaked earlier director");
        check(prior().get("signals")==foreign,"Replaced a foreign signal service");
        for (const auto* id : {"narrative","gameplay","blackboard"})
            reject([&]{prior().get(id);},"Partial service left behind");
    }
    prior().remove(late);
    prior().provide("other",foreign);
    std::weak_ptr<ISceneService> link;
    {
        GameRuntime game(runtime,registry,config);
        game.advance(1./60);
        const auto first=world.tryGet<SceneServices>(a.entity)->get("narrative");
        const auto second=world.tryGet<SceneServices>(b.entity)->get("narrative");
        auto& api=*world.tryGet<SceneServices>(a.entity);
        const auto gameplay=api.get("gameplay"), board=api.get("blackboard"), signals=api.get("signals");
        link=first;
        const std::function<Json()> load=data;
        const SceneServiceCall left{runtime,game,a,a,nullptr,nullptr,nullptr,load};
        const SceneServiceCall right{runtime,game,b,b,nullptr,nullptr,nullptr,load};
        const SceneServiceCall wrong{runtime,game,b,a,nullptr,nullptr,nullptr,load};
        const Json empty=Json::object();
        reject([&]{first->call(wrong,"open",empty);},"Foreign caller controlled a director");
        reject([&]{first->call(left,"step",empty);},"Unopened service");
        check(gameplay->call(wrong,"poll",empty).at("ready")==false,"Startup order");
        reject([&]{board->call(wrong,"write",{{"values",Json::object()}});},"Lost early write");
        first->call(left,"open",empty);
        second->call(right,"open",empty);
        check(stage=="a" && caption=="Hello","Custom bindings not used");
        auto broken=data();
        broken["narrativeStage"]["skin"]["type"]="unknown";
        reject([&]{first->call(left,"open",{{"tables",broken}});},"Unknown skin accepted");
        const auto next=first->call(left,"step",{{"next",true}});
        check(next.at("node")=="b" && stage=="b" && caption=="End","Failed open replaced active program");
        check(second->call(right,"step",empty).at("node")=="a","Cross-director state leak");

        sharedSlots(*first,*second,left,right);

        auto route=data();
        route["story"]["variables"]={{"count",1}};
        route["narrativeGameplay"]=Json::parse(R"({
            "version":1,
            "signals":[{"id":"tap","fields":[],"entry":{"next":"b"}}],
            "modules":[{"id":"shop","node":"b","publish":["tap"],"reads":["count"],"writes":["count"]}]
        })");
        auto absent=route;
        absent["narrativeGameplay"]["modules"][0]["node"]="missing";
        reject([&]{first->call(left,"open",{{"tables",absent}});},"Missing gameplay node accepted");
        first->call(left,"open",{{"tables",route}});
        check(gameplay->call(wrong,"poll",empty).at("ready")==true,"Missing module");
        reject([&]{gameplay->call(left,"poll",empty);},"Unregistered caller");
        reject([&]{board->call(wrong,"write",{{"module","shop"},{"values",{{"count",2}}}});},
               "Module identity accepted from request");
        reject([&]{board->call(wrong,"write",{{"values",{{"count","x"}}}});},"Invalid type");
        check(board->call(wrong,"read",{{"key","count"}}).at("value")==1,"Partial write");
        board->call(wrong,"write",{{"values",{{"count",4}}}});
        signals->call(wrong,"publish",{{"topic","tap"}});
        const auto event=first->call(left,"step",{{"inspect",true},{"next",true}});
        check(event.at("depth")==2 && event.at("variables").at("count")==4 &&
              event.at("payload").at("source")=="shop" && stage=="b","Signal or board isolation");
        check(first->call(left,"step",{{"next",true}}).at("node")=="a","Interrupt return");
    }
    check(link.expired() && !world.tryGet<SceneServices>(a.entity),"Shutdown leaked owned directory");
    check(world.tryGet<SceneServices>(b.entity)->get("other")==foreign,"Shutdown removed an unrelated channel");
    for (const auto* id : {"narrative","gameplay","blackboard","signals"})
        reject([&]{world.tryGet<SceneServices>(b.entity)->get(id);},"Shutdown leaked a channel");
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

#include "narrative/GameplayBridge.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender::narrative;
using Json = nlohmann::json;

void check(bool ok,const char* reason) { if (!ok) throw std::runtime_error(reason); }
template<class F> void reject(F f,const char* reason) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error(reason);
}

auto program(bool refund=false) {
    auto catalog = std::make_shared<const NarrativeCommandRegistry>(Json::parse(R"({
      "version":1,"commands":[
        {"id":"Start","handler":"state.setup","execution":"invoke","color":"#112233","category":"Game",
          "inputs":[{"id":"enter"}],"outputs":[{"id":"done"}],"parameters":[]},
        {"id":"Hint","handler":"ui.note","execution":"invoke","timeline":true,"color":"#112233","category":"Game",
          "inputs":[{"id":"show"}],"outputs":[{"id":"ok"}],
          "parameters":[{"id":"message","type":"string","default":"Hint"}]},
        {"id":"Visit","handler":"visit","execution":"await","color":"#112233","category":"Game",
          "inputs":[{"id":"shop"},{"id":"retry"}],"outputs":[{"id":"bought"},{"id":"left"}],
          "parameters":[{"id":"price","type":"integer","default":2}],
          "results":[{"id":"item","type":"string","enum":["key","none"]}]},
        {"id":"Notify","handler":"emit.paid","execution":"invoke","color":"#112233","category":"Game",
          "inputs":[{"id":"in"}],"outputs":[{"id":"ok"}],
          "parameters":[{"id":"paid","type":"boolean","default":true}]}
      ]})"));
    auto graph=Json::parse(R"({
      "storyVersion":2,"id":"bridge","revision":2,"start":"init",
      "variables":{"gold":0,"owned":false},
      "variableTypes":{"gold":{"type":"integer","minimum":0,"maximum":12}},
      "nodes":[
        {"id":"init","command":{"type":"Start","params":{},"routes":{"done":{"next":"one","input":"in"}}}},
        {"id":"one","text":"A","duration":1,"next":"shop","input":"retry",
         "cues":[{"id":"hint","time":0,"type":"Hint","params":{"message":"Press"}}]},
        {"id":"shop","command":{"type":"Visit","params":{"price":2},"routes":{
          "bought":{"next":"notice","input":"in"},"left":{"next":"no","input":"in"}}}},
        {"id":"notice","command":{"type":"Notify","params":{"paid":true},"routes":{"ok":{"next":"yes","input":"in"}}}},
        {"id":"yes","text":"Bought","duration":1,"ending":true},
        {"id":"no","text":"Left","duration":1,"ending":true},
        {"id":"ping","text":"Signal","duration":1,"ending":true}
      ]})");
    if (refund) for (auto& line : graph.at("nodes"))
        if (line.at("id")=="no") line["set"]={{"gold",{{"op","+"},{"value",1}}}};
    return std::make_shared<const NarrativeProgram>(graph,std::move(catalog));
}

auto routes() {
    return Json::parse(R"({
      "version":1,
      "signals":[
        {"id":"sale","fields":[{"id":"paid","type":"boolean"}],"handler":"emit.paid"},
        {"id":"tap","fields":[{"id":"n","type":"integer","minimum":0}],"entry":{"next":"ping"}}
      ],
      "modules":[
        {"id":"shop","node":"merchant","handlers":["visit","ui.note"],"publish":["tap"],"subscribe":["sale"],
         "reads":["gold"],"writes":["owned","gold"],
         "state":[{"id":"selected","type":"boolean","default":false}]},
        {"id":"hud","node":"screen","subscribe":["sale","tap"]}
      ]})");
}

ImmediateHandlers native() {
    return {{"state.setup",[](const Request& call,const auto& board) {
        check(call.input=="enter" && board.read("gold")==0,"Immediate handler order");
        return CommandResult{"done",Json::object(),{{"gold",5}}};
    }}};
}

void budget() {
    auto catalog=std::make_shared<const NarrativeCommandRegistry>(Json::parse(R"({
      "version":1,"commands":[
        {"id":"Hint","handler":"ui.note","execution":"invoke","timeline":true,
         "color":"#112233","category":"Game","inputs":[{"id":"in"}],"outputs":[{"id":"ok"}],
         "parameters":[]}
      ]})"));
    auto data=Json::parse(R"({
      "storyVersion":2,"id":"burst","revision":1,"start":"one","variables":{},
      "nodes":[{"id":"one","text":"A","duration":1,"next":"two"},
               {"id":"two","text":"B","duration":1,"ending":true}]
    })");
    for (auto& line : data["nodes"])
        for (unsigned i=0; i<40; ++i)
            line["cues"].push_back({{"id","hint"+std::to_string(i)},{"type","Hint"},
                                    {"params",Json::object()},{"time",line["id"]=="one" ? 1 : 0}});
    auto book=std::make_shared<const NarrativeProgram>(data,std::move(catalog));
    auto config=Json::parse(R"({"version":1,"modules":[{"id":"hud","node":"screen","handlers":["ui.note"]}]})");
    GameplayBridge game(book,config);
    game.step({1,true});
    const auto partial=game.save();
    check(partial.at("invocations").size()==64,"Input replenished the invocation budget");
    game.restore(partial);
    game.step({});
    check(game.save().at("invocations").size()==80 && game.player().cursor().consumed==40,
          "Queued work was lost at the step boundary");
}

// Two valid lines can publish more than the recipient can accept. Stop on
// the first undelivered cue, checkpoint there and resume at consumer speed.
void slowConsumer(bool broadcast) {
    auto catalog=std::make_shared<const NarrativeCommandRegistry>(Json::parse(R"({
      "version":1,"commands":[
        {"id":"Notify","handler":"item","execution":"invoke","timeline":true,
         "color":"#112233","category":"Game","inputs":[{"id":"in"}],"outputs":[{"id":"ok"}],
         "parameters":[{"id":"serial","type":"integer","default":0}]}
      ]})"));
    auto data=Json::parse(R"({
      "storyVersion":2,"id":"slow","revision":1,"start":"one","variables":{},
      "nodes":[{"id":"one","text":"A","duration":1,"next":"two"},
               {"id":"two","text":"B","duration":1,"ending":true}]
    })");
    unsigned serial=0;
    for (auto& line : data["nodes"])
        for (unsigned i=0; i<300; ++i,++serial)
            line["cues"].push_back({{"id","item"+std::to_string(i)},{"type","Notify"},
                                    {"params",{{"serial",serial}}},{"time",line["id"]=="one" ? 1 : 0}});
    auto book=std::make_shared<const NarrativeProgram>(data,std::move(catalog));
    auto config=Json::parse(broadcast ? R"({
        "version":1,"modules":[{"id":"hud","node":"screen","subscribe":["award"]}],
        "signals":[{"id":"award","handler":"item","fields":[{"id":"serial","type":"integer"}]}]
    })" : R"({"version":1,"modules":[{"id":"hud","node":"screen","handlers":["item"]}]})");
    GameplayBridge game(book,config);
    for (unsigned i=0;i<8;++i) game.step({i ? 0. : 1.,true});
    const auto full=game.save();
    check(full.at(broadcast ? "signals" : "invocations").size()==512,"Unexpected queue size");
    check(game.player().current().id=="two" && game.player().cursor().consumed==212,"Incorrect blocked cue");
    game.step({1,true});
    check(game.save()==full,"Advanced under backpressure");
    game.restore(full);
    auto consume=[&](unsigned expected) {
        auto next=broadcast ? game.receive("hud") : game.takeInvocation("hud");
        check(next && next->fields.at("serial")==expected,"Skipped or repeated a queued notification");
    };
    for (unsigned i=0;i<88;++i) {
        consume(i);
        if ((i+1)%8==0) game.step({0.016});
    }
    check(game.player().cursor().consumed==300 && game.player().canAdvance(),"Producer never resumed");
    for (unsigned i=88;i<600;++i) consume(i);
    check(!game.receive("hud") && !game.takeInvocation("hud"),"Unexpected delivery after resume");
}

void deferredConflict() {
    GameplayBridge game(program(true),routes(),native());
    game.step({0,true});
    const auto ticket=game.poll("shop").at("ticket").get<std::string>();
    game.progress("shop",ticket,{{"selected",true}});
    game.publish("shop","tap",{{"n",1}});
    game.step({});
    const CommandResult leave{"left",{{"item","none"}},{{"owned",true}}};
    game.complete("shop",ticket,leave);
    // Refund was legal on submission. The interrupting scene fills the wallet.
    game.write("shop",{{"gold",12}});
    const auto held=game.save();
    try { game.step({0,true}); }
    catch (const std::exception&) {
        const auto stuck=game.save();
        reject([&]{game.restore(stuck);},"Unexpected recovery from pending reply");
        throw std::runtime_error("Deferred reply poisoned foreground checkpoint");
    }
    const auto work=game.poll("shop");
    check(work.at("active").get<bool>() && work.at("retry").get<bool>() && work.at("ticket")!=ticket &&
          work.at("state").at("selected").get<bool>() && !game.blackboard().read("owned").get<bool>() &&
          game.blackboard().read("gold")==12 && game.player().depth()==1,"Failed reply was partially committed");
    reject([&]{game.complete("shop",ticket,leave);},"Consumed ticket became active");
    const auto retry=game.save();
    game.restore(held);
    game.step({0,true});
    check(game.save()==retry,"Restored conflict produced different pending state");
    game.restore(retry);
    const auto fresh=game.poll("shop");
    check(fresh.at("retry").get<bool>() && fresh.at("ticket")!=work.at("ticket"),"Retry was not persisted");
    auto malformed=retry;
    malformed.at("work").front()["retry"]=1;
    reject([&]{game.restore(malformed);},"Invalid retry flag");
    malformed=held;
    malformed.at("work").front()["retry"]=true;
    reject([&]{game.restore(malformed);},"Simultaneous retry and deferred reply");
    check(game.poll("shop")==fresh,"Rejected retry replaced active ticket");
    game.write("shop",{{"gold",9}});
    game.complete("shop",fresh.at("ticket"),leave);
    check(game.player().current().id=="no" && game.blackboard().read("gold")==10 &&
          game.blackboard().read("owned")==true && game.save().at("work").empty(),"Retry did not settle once");
}

void exercise() {
    const auto book = program();
    const auto config = routes();
    reject([&]{GameplayBridge bad(book,config);},"Unresolved handler");
    auto duplicate=config;
    duplicate["modules"][1]["handlers"]={"visit"};
    reject([&]{GameplayBridge bad(book,duplicate,native());},"Claimed handler twice");
    auto wrong=config;
    wrong["modules"][0]["writes"]={"unknown"};
    reject([&]{GameplayBridge bad(book,wrong,native());},"Undeclared field");
    GameplayBridge game(book,config,native());
    check(game.values("shop")==Json{{"gold",5}} && game.values("hud").empty(),"Overbroad snapshot");
    reject([&]{game.read("shop","owned");},"Unauthorized read");
    reject([&]{game.write("hud",{{"gold",6}});},"Unauthorized write");
    game.write("shop",{{"gold",4}});
    check(game.read("shop","gold")==4,"Typed patch");
    game.write("shop",{{"gold",5}});
    check(game.bindings().caller("merchant").id=="shop" && game.player().current().id=="one" &&
          game.blackboard().read("gold")==5,"Native command");
    reject([&]{game.bindings().caller("stranger");},"Foreign identity");
    const auto fresh=game.save();
    const auto invoke=game.takeInvocation("shop");
    check(invoke && invoke->source=="show" && invoke->topic=="Hint" && invoke->fields.at("message")=="Press" &&
          !game.takeInvocation("shop"),"Timeline invocation");
    game.restore(fresh);
    check(game.takeInvocation("shop").has_value(),"Queued invocation was lost");
    game.step({0,true});
    const auto request=game.poll("shop");
    const auto ticket=request.at("ticket").get<std::string>();
    check(request.at("active") && request.at("handler")=="visit" && request.at("input")=="retry" &&
          request.at("params").at("price")==2 && !game.poll("hud").at("active").get<bool>(),"Await metadata");
    game.progress("shop",ticket,{{"selected",true}});
    const auto held=game.save();
    game.step({100,true});
    check(game.save()==held,"Suspended clock drift");
    const CommandResult success{"bought",{{"item","key"}},{{"owned",true},{"gold",3}}};
    reject([&]{game.complete("hud",ticket,success);},"Foreign completion");
    reject([&]{game.progress("shop",ticket,{{"selected",1}});},"Untyped state");
    reject([&]{game.complete("shop",ticket,{"bought",{{"item","bad"}}});},"Untyped result");
    reject([&]{game.complete("shop",ticket,{"other",{{"item","key"}}});},"Invalid branch");
    reject([&]{game.complete("shop",ticket,{"bought",{{"item","key"}},{{"owned",true},{"gold",-2}}});},"Invalid board");
    reject([&]{game.publish("hud","tap",{{"n",1}});},"Foreign publisher");
    reject([&]{game.publish("shop","tap",{{"n","x"}});},"Untyped signal");
    check(game.save()==held,"Partial write on rejection");
    game.publish("shop","tap",{{"n",7}});
    const auto saved=game.save();
    game.restore(saved);
    const auto live=game.poll("shop");
    const auto resumed=live.at("ticket").get<std::string>();
    check(resumed!=ticket && live.at("state").at("selected")==true && game.save()==saved,"Restore lease or state");
    reject([&]{game.complete("shop",ticket,success);},"Stale request");
    game.step({0,true});
    check(game.player().depth()==2 && game.player().current().id=="ping" &&
          game.player().cursor().payload.at("fields").at("n")==7 && !game.poll("shop").at("active").get<bool>(),
          "Signal did not interrupt suspended gameplay");
    check(game.receive("hud")->fields.at("n")==7,"Signal fan-out");
    game.complete("shop",resumed,success);
    check(game.blackboard().read("gold")==5,"Background reply applied to interruption");
    reject([&]{game.complete("shop",resumed,success);},"Duplicate deferred reply");
    const auto deferred=game.save();
    game.restore(deferred);
    game.step({0,true});
    check(game.player().current().id=="yes" && game.player().depth()==1 &&
          game.blackboard().read("gold")==3 && game.blackboard().read("owned")==true,"Resume and branch");
    const auto notify=game.save();
    check(game.player().result().at("item")=="key" && notify.at("story").at("resultType")=="Visit",
          "Notification erased the awaited result");
    check(game.receive("shop")->fields.at("paid")==true && game.receive("hud")->source=="narrative",
          "Reverse announcement");
    game.step({0,true});
    check(game.player().finished(),"Finish");
    game.publish("shop","tap",{{"n",0}});
    game.step({});
    check(game.player().current().id=="ping" && game.player().depth()==1,"Trigger after finish");
    game.restore(held);
    game.complete("shop",game.poll("shop").at("ticket"),{"left",{{"item","none"}}});
    check(game.player().current().id=="no" && game.blackboard().read("gold")==5 &&
          !game.receive("hud") && !game.takeInvocation("shop"),"Alternative output or stale queue");
    const auto before=game.save();
    const auto invalid=[&](Json snapshot,const char* path,Json value) {
        snapshot[Json::json_pointer(path)]=std::move(value);
        reject([&]{game.restore(snapshot);},path);
        check(game.save()==before,"Corrupt slot leaked partial state");
    };
    invalid(held,"/work/0/reply",deferred.at("work").at(0).at("reply"));
    invalid(deferred,"/story/frames/1/payload",Json::object());
    invalid(held,"/work",Json::array());
    invalid(held,"/work/0/module","hud");
    invalid(held,"/work/0/frame",1);
    invalid(held,"/work/0/state/selected",1);
    invalid(deferred,"/work/0/reply/output","missing");
    invalid(deferred,"/story/frames/1/payload/fields/n",-1);
    invalid(notify,"/story/result/item","unknown");
    invalid(saved,"/signals/0/source","hud");
    invalid(notify,"/signals/0/to","bad");
    invalid(fresh,"/invocations/0/source","bad");
}
} // namespace

int main() try {
    exercise();
    deferredConflict();
    budget();
    slowConsumer(false);
    slowConsumer(true);
    std::cout << "Gameplay invoke, typed updates, await interruption, branch, signal and restore passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

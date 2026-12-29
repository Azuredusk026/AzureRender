#include "narrative/Stage.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace azurerender::narrative;
using Json = nlohmann::json;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class F> void reject(F action, const char* message) {
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

auto commands() {
    return std::make_shared<const NarrativeCommandRegistry>(Json::parse(R"({
      "version":1,
      "commands":[
        {"id":"Shot","category":"Stage","color":"#123456","execution":"stage","timeline":true,
         "handler":"camera.cut","inputs":[{"id":"in"}],"outputs":[{"id":"out"}],
         "parameters":[{"id":"view","type":"string","default":"A"}]},
        {"id":"Tick","category":"Game","color":"#123456","execution":"invoke","timeline":true,
         "handler":"game.tick","inputs":[{"id":"in"}],"outputs":[{"id":"ok"}],"parameters":[]},
        {"id":"Open","category":"Game","color":"#123456","execution":"await",
         "handler":"game.open","inputs":[{"id":"normal"},{"id":"again"}],
         "outputs":[{"id":"yes"},{"id":"no"}],
         "parameters":[{"id":"amount","type":"integer","default":0}],
         "results":[{"id":"granted","type":"boolean"}]}
      ]})"));
}

Json graph() {
    return Json::parse(R"({
      "storyVersion":2,"id":"test","revision":7,"start":"setup",
      "variables":{"owned":false,"amount":0,"name":"A"},
      "variableTypes":{"amount":{"type":"integer","minimum":0,"maximum":9}},
      "nodes":[
        {"id":"setup","command":{"type":"Shot","params":{"view":"A"},"routes":{"out":{"next":"hello","input":"in"}}}},
        {"id":"hello","speaker":"A","text":"One","duration":2,"set":{"amount":{"op":"+=","value":1}},
         "cues":[
           {"time":0.5,"type":"Shot","id":"s","params":{"view":"B"}},
           {"time":1,"type":"Tick","id":"a","params":{}},
           {"time":1,"type":"Tick","id":"b","params":{}}
         ],"next":"game","input":"again"},
        {"id":"game","command":{"type":"Open","params":{"amount":2},"routes":{
          "yes":{"next":"paid","input":"in"},"no":{"next":"no","input":"in"}}}},
        {"id":"paid","text":"Two","duration":1,"choices":[
           {"id":"take","text":"OK","when":{"owned":true,"amount":{"op":">=","value":2}},
            "set":{"amount":{"op":"-=","value":1}},"next":"end"}],"next":"no"},
        {"id":"no","text":"No","duration":0,"ending":true},
        {"id":"end","text":"End","duration":0,"ending":true},
        {"id":"signal","text":"Ping","duration":1,"ending":true}
      ]
    })");
}

struct Probe final : IStageAdapter, IPresentationSkin {
    mutable int calls = 0;
    std::string last, line;
    void validate(const StageAction& action) const override {
        check(action.handler == "camera.cut","Gameplay leaked into the stage");
        ++calls;
    }
    void apply(const StageSample& sample) override {
        last.clear();
        for (const auto& event : sample.actions) last = event.parameters.at("view").get<std::string>();
    }
    void show(const DialoguePage& page) override { line = page.text; }
};

void verify() {
    auto program = std::make_shared<const NarrativeProgram>(graph(),commands());
    Probe stage, skin;
    validateStage(*program,stage);
    check(stage.calls == 2,"Did not validate inactive keys");
    NarrativeExecutor player(program), other(program);
    check(player.current().id == "hello" && player.blackboard().read("amount") == 1,"Node entry");
    const auto start = player.save();
    present(player,stage,skin);
    check(stage.last == "A" && skin.line == "One","Prelude or skin");
    auto frame = player.cursor();
    frame.seconds = 1.8;
    stage.apply(sampleStage(*program,frame));
    check(stage.last == "B" && player.save() == start,"Seeking dispatched a gameplay action");
    player.tick(.5);
    present(player,stage,skin);
    check(stage.last == "B","Shot boundary");
    check(!player.canAdvance(),"Exposed a premature action");
    reject([&]{player.advance();},"Skipped an unconsumed gameplay cue");
    player.tick(.5);
    auto first = *player.request();
    check(first.cue == "a" && first.schema.handler == "game.tick","First cue");
    auto fork = player;
    NarrativeExecutor parallel(program);
    parallel.tick(1);
    reject([&]{parallel.complete(first,"ok",Json::object());},"Same graph allowed cross-project completion");
    reject([&]{fork.complete(first,"ok",Json::object());},"Accepted a request from a different session");
    check(fork.save()==player.save(),"Alien request modified the fork");
    player.complete(first,"ok",Json::object());
    check(player.request()->cue == "b","Equal-time ordering");
    reject([&]{player.complete(first,"ok",Json::object());},"Duplicate completion");
    const auto mid = player.save();
    player.restore(mid);
    check(player.save() == mid && player.request()->cue == "b","Cue replayed");
    player.complete(*player.request(),"ok",Json::object());
    player.advance();
    const auto waiting = player.save();
    const auto old = *player.request();
    check(old.parameters.at("amount") == 2 && old.input == "again","Wrong entry or parameters");
    player.tick(10);
    reject([&]{player.advance();},"Advanced while waiting");
    reject([&]{player.blackboard().write({{"owned",true},{"amount",10}});},"Partially wrote an invalid patch");
    reject([&]{player.blackboard().write({{"amount",2.5}});},"Bad integer");
    reject([&]{player.blackboard().write({{"absent",1}});},"Undeclared variable");
    reject([&]{player.complete(old,"yes",{{"granted",1}},{{"amount",2}});},"Bad result");
    reject([&]{player.complete(old,"bad",{{"granted",true}});},"Bad output");
    check(player.save() == waiting,"Failure modified waiting state");
    player.interrupt("signal",{{"key","x"}});
    const auto interrupted = player.save();
    player.restore(interrupted);
    check(player.depth() == 2 && player.cursor().payload.at("key") == "x","Signal payload");
    player.advance();
    check(player.save() == waiting,"Interrupt did not resume original request");
    reject([&]{player.complete(old,"yes",{{"granted",true}});},"Accepted pre-restore callback");
    player.complete(*player.request(),"yes",{{"granted",true}},{{"owned",true},{"amount",2}});
    check(player.current().id == "paid" && player.options().size() == 1 && player.result().at("granted") == true,
          "Result did not select branch");
    reject([&]{player.advance();},"Bypassed a visible choice");
    player.advance("take");
    check(player.current().id == "end" && player.blackboard().read("amount") == 1,"Choice assignment");
    player.advance();
    check(player.finished(),"Termination");
    player.interrupt("signal",Json::object());
    check(!player.finished() && player.depth() == 1,"Signal after termination");
    player.restore(waiting);
    player.complete(*player.request(),"no",{{"granted",false}});
    check(player.current().id == "no","Alternative route");
    check(other.save() == start,"State escaped into another instance");
    const auto unchanged = player.save();
    const auto rejectSave = [&](const char* field, Json value) {
        auto invalid = start;
        invalid[Json::json_pointer(field)] = value;
        reject([&]{player.restore(invalid);},field);
        check(player.save() == unchanged,"Partial restore");
    };
    rejectSave("/revision",8);
    rejectSave("/finished",true);
    rejectSave("/board/amount",-1);
    rejectSave("/frames/0/consumed",2);
    rejectSave("/frames/0/time",std::numeric_limits<double>::infinity());
    rejectSave("/frames/0/position/node","game");
    rejectSave("/frames/0/prelude/0/node","signal");
    rejectSave("/result",{{"granted",true}});
    rejectSave("/frames",Json::array());
    auto unfinished = graph();
    unfinished["nodes"][4].erase("ending");
    reject([&]{NarrativeProgram bad(unfinished,commands());},"Dead end accepted for play");
    auto draft = std::make_shared<const NarrativeProgram>(unfinished,commands(),NarrativeProgram::Mode::Draft);
    check(draft->instruction("no").text=="No","Draft lost incomplete line");
    reject([&]{NarrativeExecutor session(draft);},"Draft data reached player");
    auto invalid = graph();
    invalid["nodes"][1]["tracks"]=Json::array();
    reject([&]{NarrativeProgram bad(invalid,commands());},"Silently ignored unbound legacy tracks");
    invalid = graph();
    invalid["nodes"][1]["set"]["owned"] = 1;
    reject([&]{NarrativeProgram bad(invalid,commands());},"Ill-typed entry accepted");
}
void progress() {
    // The run limit throttles a long chain. It cannot rescue a graph that
    // can never return to the player, even across multiple ticks.
    auto loop = graph();
    auto tick = Json::parse(R"({"id":"tick","command":{"type":"Tick","params":{},
        "routes":{"ok":{"next":"setup","input":"in"}}}})");
    loop["nodes"].push_back(tick);
    loop["nodes"][0]["command"]["routes"]["out"]["next"]="tick";
    reject([&]{NarrativeProgram bad(loop,commands());},"Automatic invoke/scene loop accepted");
    const NarrativeProgram draft(loop,commands(),NarrativeProgram::Mode::Draft);
    check(draft.instruction("tick").routes.at("ok").node=="setup","Unfinished route lost during authoring");

    auto invalid = graph();
    invalid["nodes"][0]["command"]["routes"]["out"]["next"]="setup";
    reject([&]{NarrativeProgram bad(invalid,commands());},"Unbounded stage cycle accepted");
    // Genuine choices remain valid, including a retry loop with no line
    // between one suspended call and the next.
    auto game = graph();
    game["nodes"][2]["command"]["routes"]["no"]={{"next","game"},{"input","again"}};
    NarrativeProgram retry(game,commands());
    check(retry.entry("game","again").input=="again","Interactive retry unexpectedly removed");

    auto forks=commands()->descriptors();
    auto& fork=forks.at(2);
    fork["execution"]="invoke";
    auto catalog=std::make_shared<const NarrativeCommandRegistry>(Json{{"version",1},{"commands",forks}});
    NarrativeProgram branching(game,catalog);
    check(branching.instruction("game").routes.size()==2,"A legal exit was ignored");
    auto repeating=game;
    repeating["nodes"][0]["command"]["routes"]["out"]={{"next","game"},{"input","again"}};
    repeating["nodes"][2]["command"]["routes"]["no"]={{"next","setup"},{"input","in"}};
    reject([&]{NarrativeProgram bad(repeating,catalog);},"A cycle can accumulate unlimited stage actions");
    game["nodes"][2]["command"]["routes"]["yes"]={{"next","game"},{"input","normal"}};
    reject([&]{NarrativeProgram bad(game,catalog);},"Closed multi-port component accepted");

    auto chain=graph();
    auto& rows=chain.at("nodes");
    for (int i=1;i<=64;++i) {
        Json copy=rows[0];
        const auto id="shot"+std::to_string(i);
        copy["id"]=id;
        copy["command"]["routes"]["out"]["next"]=chain.at("start");
        rows.push_back(std::move(copy));
        chain["start"]=id;
        if (i==63) {
            auto program=std::make_shared<const NarrativeProgram>(chain,commands());
            NarrativeExecutor limit(program);
            check(limit.cursor().prelude.size()==64 && limit.current().id=="hello","Valid stage prefix rejected");
        }
    }
    reject([&]{NarrativeProgram bad(chain,commands());},"Excessive automatic stage prefix accepted");
}
void relay() {
    auto plan=graph();
    auto& rows=plan.at("nodes");
    auto call=Json::parse(R"({"id":"notify","command":{"type":"Tick","params":{},
        "routes":{"ok":{"next":"hello","input":"in"}}}})");
    rows[0]["command"]["routes"]["out"]["next"]="notify";
    rows.push_back(call);
    const auto run=[](const Json& story) {
        return NarrativeExecutor(std::make_shared<const NarrativeProgram>(story,commands()));
    };
    auto first=run(plan);
    auto resumed=run(plan);
    resumed.restore(first.save());
    resumed.complete(*resumed.request(),"ok",Json::object());
    Probe stage,skin;
    present(resumed,stage,skin);
    check(stage.last=="A" && skin.line=="One","An immediate invocation swallowed its preceding camera");
    stage.last="prior";
    present(first,stage,skin);
    check(stage.last=="prior" && skin.line.empty(),"A pending call published an early stage change");
    auto saved=resumed.save();
    auto restored=run(plan);
    restored.restore(saved);
    present(restored,stage,skin);
    check(stage.last=="A" && !restored.request(),"Restore lost camera or replayed an invocation");
    auto invalid=saved;
    invalid["frames"][0]["position"]["node"]="paid";
    reject([&]{ restored.restore(invalid); },"Restored a prelude across dialogue and await");
    check(restored.save()==saved,"Rejected chain mutated playback");

    Json second=rows[0];
    second["id"]="second";
    second["command"]["params"]["view"]="C";
    second["command"]["routes"]["out"]={{"next","game"},{"input","normal"}};
    rows.back()["command"]["routes"]["ok"]["next"]="second";
    rows.push_back(second);
    auto paused=run(plan);
    paused.complete(*paused.request(),"ok",Json::object());
    check(paused.cursor().prelude.size()==2 && paused.current().id=="game","Stage segments lost before await");
    paused.restore(paused.save());
    present(paused,stage,skin);
    check(stage.last=="C","Stage order across invoke");
    paused.complete(*paused.request(),"no",{{"granted",false}});
    check(paused.cursor().prelude.empty(),"Stage leaked past await");
}
} // namespace

int main() {
    bool passed = true;
    for (const auto test : {verify, progress, relay}) {
        try { test(); }
        catch (const std::exception& ex) {
            std::cerr << ex.what() << '\n';
            passed = false;
        }
    }
    if (!passed) return 1;
    std::cout << "Narrative IR, stage projection, async frames, branching and checkpoint isolation passed\n";
    return 0;
}

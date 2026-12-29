#include "narrative/CommandValidation.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace azurerender::narrative;
using Json = nlohmann::json;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class F>
void reject(F probe, const char* message) {
    try { probe(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

void commands() {
    const auto manifest = Json::parse(R"({
        "version":1,"commands":[
          {"id":"Adjust","category":"System","handler":"score.adjust","color":"#503Fd0",
           "execution":"invoke","timeline":true,"inputs":[{"id":"in"}],"outputs":[{"id":"out"}],
           "parameters":[
             {"id":"stat","type":"string","enum":["hp","xp"],"default":"hp","minBytes":1},
             {"id":"delta","type":"integer","minimum":-9,"maximum":9,"default":3},
             {"id":"scale","type":"number","minimum":0.1,"default":1},
             {"id":"clamp","type":"boolean","default":true}]},
          {"id":"Wait","category":"Flow","title":"Play","handler":"board.open","color":"#324abc",
           "execution":"await","inputs":[{"id":"start"},{"id":"again","label":"Retry"}],
           "outputs":[{"id":"ok"},{"id":"back"}],"parameters":[],
           "results":[{"id":"points","type":"integer","minimum":0}]}
        ]})");
    NarrativeCommandRegistry catalog(manifest);
    const auto& schema = catalog.at("Adjust");
    const auto defaults = schema.parameters.defaults();
    check(catalog.entries().size()==2 && catalog.descriptors()==manifest["commands"],"Schema identity");
    check(schema.rgb==0x503fd0 && defaults.at("delta")==3 && defaults.at("clamp")==true,"Schema defaults");
    schema.parameters.validate(defaults);
    check(catalog.at("Wait").input("again").label=="Retry","Named input");
    catalog.at("Wait").results.validate({{"points",42}});
    reject([&]{ catalog.at("Wait").results.validate({{"points",-1}}); },"Wrong result accepted");
    reject([&]{ catalog.add(manifest["commands"][1]); },"Repeated id accepted");
    check(catalog.descriptors().size()==2,"Failed update was visible");
    const auto invalid = [&](const char* pointer, Json value) {
        auto file=manifest;
        file[Json::json_pointer(pointer)] = std::move(value);
        reject([&]{ NarrativeCommandRegistry bad(file); },pointer);
    };
    invalid("/version",2);
    invalid("/commands/0/handler","load()");
    invalid("/commands/0/inputs",Json::array());
    invalid("/commands/0/execution","magic");
    invalid("/commands/0/color","#1234q0");
    invalid("/commands/0/parameters/0/enum",Json::array({"hp","hp"}));
    invalid("/commands/0/parameters/0/minimum",1);
    invalid("/commands/0/parameters/1/default",3.5);
    invalid("/commands/0/parameters/1/type","object");
    invalid("/commands/0/parameters/1/maximum",-15);
    invalid("/commands/0/parameters/1/minimum",-9007199254740992LL);
    invalid("/commands/0/parameters/2/default",std::numeric_limits<double>::infinity());
    invalid("/commands/0/parameters/3/default",1);
    invalid("/commands/0/parameters/3/id","stat");
    invalid("/commands/1/timeline",true);
    invalid("/commands/0/timeline",1);
    invalid("/commands/1/outputs/1/id","ok");

    auto graph = Json::parse(R"({"nodes":[
      {"id":"line","cues":[{"id":"a","type":"Adjust","time":0,"params":{}}]},
      {"id":"play","command":{"type":"Wait","params":{},"routes":{
        "ok":{"next":"line","input":"in"},"back":{"next":"play","input":"again"}}}}]})");
    graph["nodes"][0]["cues"][0]["params"] = defaults;
    validateCommands(graph,catalog);
    check(defaultInput(graph["nodes"][1],catalog)=="start","Default input");
    const auto invalidCall = [&](const char* pointer, Json value) {
        auto copy = graph;
        copy[Json::json_pointer(pointer)] = std::move(value);
        reject([&]{ validateCommands(copy,catalog); },pointer);
    };
    invalidCall("/nodes/1/command/routes/ok/next","unknown");
    invalidCall("/nodes/1/command/routes/back/input","unknown");
    invalidCall("/nodes/1/command/routes/ok/input","again");
    invalidCall("/nodes/1/command/routes/other",Json::object());
    invalidCall("/nodes/1/command/params/x",5);
    invalidCall("/nodes/1/next","line");
    invalidCall("/nodes/1/text","shadow");
    invalidCall("/nodes/0/cues/0/time",true);
    invalidCall("/nodes/0/cues/0/params/stat","mp");
    invalidCall("/nodes/0/cues/0/params/delta",10);
    invalidCall("/nodes/0/cues/0/params/scale","1");
    invalidCall("/nodes/0/cues/0/params/clamp",0);
    invalidCall("/nodes/0/cues/0/type","Wait");
    invalidCall("/nodes/0/cues/0/type","absent");
    invalidCall("/nodes/0/cues/0/time",-1);
    invalidCall("/nodes/0/cues/-",graph["nodes"][0]["cues"][0]);
    graph["nodes"][0]["cues"][0]["time"]=-1;
    graph["nodes"][1]["command"]["params"]["extra"]=false;
    const auto issues=inspectCommands(graph,catalog);
    check(issues.size()==2 && issues[0].node=="line" && issues[0].field=="cues" &&
          issues[1].node=="play" && issues[1].field=="command","Diagnostics lost a node");
}
}

int main() try {
    commands();
    std::cout << "Command schemas, defaults, records, ports and timeline validation passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json=nlohmann::json;
void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}

story::StoryStage::TextClock caption(const Json& document,double speed) {
    check(document.at("id")=="book" && speed==2.,"Timing policy inputs");
    return [](const Json& line) { return line.at("id")=="a" ? 3. : .25; };
}

void exercise() {
    auto registry=std::make_shared<const narrative::NarrativeCommandRegistry>(Json::parse(R"({
      "version":1,"commands":[
        {"id":"Shot","category":"Stage","color":"#123456","execution":"stage","timeline":true,
         "handler":"camera.cut","inputs":[{"id":"in"}],"outputs":[{"id":"out"}],
         "parameters":[{"id":"view","type":"string","default":"A"}]}
      ]})"));
    auto data=Json::parse(R"({
      "storyVersion":2,"id":"book","revision":1,"start":"a","charactersPerSecond":2,
      "chapters":[{"id":"ch","title":"A","scenes":[{"id":"s","title":"S","nodes":["a","b"]}]}],
      "nodes":[
        {"id":"b","text":"B","ending":true,"duration":0},
        {"id":"a","text":"甲A","duration":0,"next":"b"}
      ]})");
    story::StoryDocument plain(data,{story::programProjection},registry);
    check(plain.nodes().front().id=="a" && plain.nodes().front().duration==1. &&
          plain.textEnd("b")==.5 && plain.value()==data,"Outline, plain timing or immutable source");
    auto& line=data.at("nodes").back();
    const auto key=Json::parse(R"({"id":"view","time":2,"type":"Shot","params":{"view":"B"}})");
    story::editTimeline(line,{{"action","add"},{"lane","cue:Shot"},{"key",key}});
    story::StoryDocument timed(data,{story::programProjection,caption},registry);
    check(timed.textEnd("a")==3. && timed.nodes().front().duration==3. &&
          timed.textEnd("b")==.25 && timed.sample("a",1.).empty(),"Custom text clock");
    check(timed.sample("a",2.).at(0).at("params").at("view")=="B","Schema timeline sampling");
    story::editTimeline(line,{{"action","move"},{"lane","cue:Shot"},{"index",0},{"expected",key},{"time",4}});
    story::StoryDocument moved(data,{story::programProjection,caption},registry);
    check(moved.nodes().front().duration==4. && moved.sample("a",2.).empty() &&
          !timed.sample("a",2.).empty() && plain.sample("a",2.).empty(),"Independent timelines");
    const auto invalid=[](const Json&,double) -> story::StoryStage::TextClock {
        return [](const Json&) {return std::numeric_limits<double>::infinity();};
    };
    try {
        story::StoryDocument bad(data,{story::programProjection,invalid},registry);
    } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Accepted an unbounded text clock");
}
} // namespace

int main() try {
    exercise();
    std::cout << "Standalone narrative document, table order, timing and sampling passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

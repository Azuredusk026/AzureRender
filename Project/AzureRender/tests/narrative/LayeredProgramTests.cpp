#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/stages/Layered2DStageAdapter.hpp"
#include "plugins/narrative/stages/LayeredStory.hpp"
#include "narrative/GameplayBridge.hpp"
#include "assets/Scene2D.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using namespace azurerender::narrative;
using Json=nlohmann::json;

void require(bool value,const char* message) {
    if (!value) throw std::runtime_error(message);
}

Json file(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Missing source " + path.string());
    return Json::parse(input);
}

void exercise(const std::filesystem::path& root) {
    const auto layers=Scene2D::parse(file(root/"board.azure2d")).layers();
    const auto config=file(root/"board-stage.azluadata").at("value");
    const auto gameplay=file(root/"board-gameplay.azluadata").at("value");
    const auto commands=file(root/"commands.azluadata").at("value");
    const auto catalog=std::make_shared<const NarrativeCommandRegistry>(commands);
    auto graph=file(root/"legacy.azluadata").at("value");
    graph["presets"]["still"].push_back(Json::array({"pose","cube",16,20,.5,1,0}));
    graph["variables"].update(file(root/"graph.azluadata").at("value").at("variables"));
    graph["nodes"][0]["next"]="play";
    graph["nodes"].push_back(Json::parse(R"({
      "id":"play","command":{"type":"PlayMinigame","params":{"goal":2},
       "routes":{"win":{"next":"end","input":"in"},"leave":{"next":"start","input":"in"}}}
    })"));
    graph["chapters"][0]["scenes"][0]["nodes"].push_back("play");
    auto load=[&](Json data) {
        auto project=story::layeredProgram(data,layers,NarrativeProgram::Mode::Playback);
        return std::make_shared<const story::StoryDocument>(std::move(data),std::move(project),catalog);
    };
    const auto doc=load(graph);
    require(doc->value()==graph && doc->projection().tracks(),"Lost authored fields or timeline codec");
    const std::shared_ptr<const NarrativeProgram> program(doc,doc->projection().program());
    require(program && program->playable(),"Missing executable graph");
    Layered2DState state;
    Layered2DStageAdapter stage(config,layers,state,[doc](const std::string& id,double seconds) {
        return doc->sample(id,seconds);
    });
    validateStage(*program,stage);
    GameplayBridge game(program,gameplay);
    stage.apply(sampleStage(*program,game.player().cursor()));
    require(state.poses.at("cube").offset[0]==16 && state.poses.at("cube").opacity==.5,"Preset ignored");
    game.step({0,true});
    const auto ticket=game.poll("board").at("ticket").get<std::string>();
    game.progress("board",ticket,{{"points",1}});
    const auto pending=game.save();
    game.complete("board",ticket,{"leave",{{"points",1}}});
    require(game.player().current().id=="start","Wrong cancel branch");
    game.restore(pending);
    const auto resumed=game.poll("board");
    require(resumed.at("ticket")!=ticket && resumed.at("state").at("points")==1,"Lost progress");
    game.complete("board",resumed.at("ticket").get<std::string>(),{"win",{{"points",2}},{{"points",2}}});
    stage.apply(sampleStage(*program,game.player().cursor()));
    require(game.player().current().id=="end" && game.blackboard().read("points")==2 &&
            game.blackboard().read("visits")==1 && state.poses.at("cube").offset[1]==20,"Lost authored branch");

    for (int bad=0; bad!=3; ++bad) {
        auto invalid=graph;
        if (bad==0) invalid["nodes"][0]["preset"]="missing";
        if (bad==1) invalid["nodes"][0]["timeLine"]=Json::object();
        if (bad==2) invalid["player"]={{"title","requires a full VN player"}};
        bool rejected=false;
        try { load(std::move(invalid)); }
        catch (const std::exception&) { rejected=true; }
        require(rejected,"Unrecognized data silently discarded");
    }
}
} // namespace

int main(int argc,char** argv) try {
    require(argc==2,"Expected the project assets directory");
    exercise(std::filesystem::u8path(argv[1]));
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

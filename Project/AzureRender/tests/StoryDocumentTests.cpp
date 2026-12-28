#include "assets/Scene2D.hpp"
#include "editor/story/StoryDocument.hpp"
#include "editor/workbench/LayeredSequencePreview.hpp"
#include "runtime/Layered2DCommands.hpp"
#include "runtime/LuaDataset.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

void require(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

template<class F>
void reject(F check, const char* message) {
    try { check(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

void inspect(const std::filesystem::path& root) {
    const auto scene = Scene2D::load(root / "platform.azure2d").layers();
    std::ifstream stream(root / "story.azluadata");
    const auto data = Json::parse(stream).at("value");
    story::StoryDocument doc(data, *scene);
    require(doc.nodes().size() == 3 && doc.nodes()[1].id == "signal" &&
            doc.nodes()[1].chapter == "station" && doc.nodes()[1].fragment == "platform" &&
            doc.speaker(doc.node("signal")) == "Nia", "Outline order or speaker was lost");
    std::size_t remaining = lua_data::dataValues;
    const auto reopened = lua_data::parseDataset(doc.encode(), remaining);
    require(reopened == data, "Reopening changed authored story data");

    LayeredSequencePreview preview;
    preview.load(scene, reopened);
    require(preview.nodes().at(1).id == "signal", "Workbench did not use chapter order");
    preview.seek({"pan", .25});
    const auto first = preview.frame();
    require(first->camera[0] == 12.5F && first->lightVectors.at(0)[0] == 260 &&
            first->poses.at("face").variant == 2 && first->poses.at("coat").opacity == 1,
            "Smooth, linear or speaking expression sample failed");
    preview.seek({"pan", .7});
    require(preview.frame()->poses.at("face").variant == 1, "Blink override missing");
    preview.seek({"signal", .3});
    const auto middle = preview.frame();
    require(middle->transition && middle->transition->progress == .5F && middle->camera[0] == 32 &&
            middle->poses.at("coat").offset[0] == 26 && middle->transition->outgoing->camera[0] == 80,
            "Transition preview lost the outline origin or the separate pose tween");
    preview.seek({"signal", .3, "quiet", "wipe", "curtain.png", .4});
    require(preview.frame()->transition->outgoing->poses.at("coat").opacity == 0 &&
            preview.frame()->transition->rule == "curtain.png", "Explicit branch or rule was ignored");
    preview.seek({"signal", .3});
    require(preview.frame()->camera == middle->camera && preview.frame()->transition->outgoing->seconds == 1.F,
            "Rewinding a transition depended on the last preview");
    preview.seek({"signal", 1});
    const auto& lit = *preview.frame();
    require(lit.poses.at("face").variant == 3 && lit.poses.at("coat").offset[0] == 52 &&
            lit.post.bloomStrength == .85F && lit.post.lutContribution == .82F &&
            lit.post.lensRain == .55F, "A seek must sample the requested node without an incoming transition");
    preview.seek({"quiet", 1});
    require(preview.frame()->poses.at("coat").opacity == 0 && preview.frame()->poses.at("face").opacity == 0 &&
            preview.frame()->post.lensRain == 0, "An absent actor or previous post effect leaked");
    preview.seek({"pan", .25});
    require(first->camera == preview.frame()->camera && first->poses.at("face").variant == 2,
            "Seeking mutated a published frame");
    const auto published = preview.frame();
    reject([&] { preview.seek({"absent", 0}); }, "Unknown node accepted");
    reject([&] { preview.seek({"pan", std::numeric_limits<double>::quiet_NaN()}); }, "NaN cursor accepted");
    const auto invalid = [&](const char* pointer, Json value) {
        auto bad = data;
        bad[Json::json_pointer(pointer)] = std::move(value);
        reject([&] { preview.load(scene, bad); }, pointer);
        require(preview.frame() == published && preview.cursor().id == "pan", "Bad input replaced a valid preview");
    };
    invalid("/storyVersion", 3);
    invalid("/chapters/0/scenes/0/nodes/1", "pan");
    invalid("/cast/guide/expressions/smile/face", 4);
    invalid("/nodes/0/actors/0/expression", "absent");
    invalid("/nodes/0/choices/1/next", "absent");
    invalid("/nodes/0/tracks/0/end", 0);
    invalid("/nodes/0/tracks/1/to/1", 7);
    invalid("/nodes/0/tracks/1/to/0", "pose");
    invalid("/nodes/0/actors/0/scale", -1);
    invalid("/presets/gold/1", Json::array({"time", 2}));
    invalid("/presets/gold/1", Json::array({"pose", "face", 0, 0, 1, 1, 0}));
    invalid("/skin/ui", "other.rml");
    invalid("/nodes/2/choices/0/set/lit", "true");
    invalid("/presets/dusk/9/1", 1);
    invalid("/nodes/2/audio", Json::array({{{"volume", 3}, {"entity", "bus"}}}));
    invalid("/nodes/2/transitionEffect/kind", "wipe");
    invalid("/nodes/2/transitionEffect/rule", "unlisted.png");
    invalid("/nodes/2/transitionEffect/softness", 0);
    invalid("/nodes/2/transitionEffect/start", 86400);

    auto extra = data;
    extra["nodes"][0]["duration"] = .1;
    extra["nodes"][0]["tracks"].push_back(Json::parse(R"({
        "from":["pose","face",0,0,1,1,0],"to":["pose","face",20,0,1,1,3],"start":1,"end":3})"));
    preview.load(scene, extra);
    require(preview.nodes().front().duration == 3, "Scrubbing truncated the last track");
    preview.seek({"pan", 2});
    require(preview.frame()->poses.at("face").offset[0] == 10 && preview.frame()->poses.at("face").variant == 0,
            "A cast pose track interpolated a discrete variant");
    preview.seek({"pan", 3});
    require(preview.frame()->poses.at("face").variant == 3, "Missing terminal pose key");

    auto keyed = data;
    auto& preset = keyed["presets"]["dusk"];
    preset.push_back(Json::array({"motion", "coat", 0, 0}));
    preset.push_back(Json::array({"motion", "face", 1, 1}));
    preset.push_back(Json::array({"lightColor", 0, 1, 1, 1, 1}));
    preset.push_back(Json::array({"lightColor", 1, 1, 1, 1, 1}));
    keyed["nodes"][0]["tracks"] = Json::parse(R"([
        {"from":["motion","coat",0,0],"to":["motion","coat",4,8],"start":0,"end":1},
        {"from":["lightColor",1,1,1,1,1],"to":["lightColor",1,0,0,0,4],"start":0,"end":1},
        {"from":["lensWeatherFirst",false],"to":["lensWeatherFirst",true],"start":0,"end":1}
    ])");
    preview.load(scene, keyed);
    preview.seek({"pan", .5});
    const auto mid = preview.frame();
    require(mid->motion.at("coat")[0] == 2 && mid->motion.at("face")[0] == 1 &&
            mid->lightColors.at(0)[0] == 1 && mid->lightColors.at(1)[0] == .5F &&
            mid->lightColors.at(1)[3] == 2.5F && mid->post.lensWeatherFirst == false,
            "Motion, light or discrete tracks changed unrelated targets");
    preview.seek({"pan", 1});
    require(preview.frame()->post.lensWeatherFirst == true, "Discrete lens order key was lost");
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected a visual novel fixture directory");
    inspect(std::filesystem::u8path(argv[1]));
    std::cout << "Story v2 outline, round trip, workbench, tracks, cast, reset and rejection passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

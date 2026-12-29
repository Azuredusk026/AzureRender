#include "assets/Scene2D.hpp"
#include "assets/Layered2DProjection.hpp"
#include "assets/Layered2DBindings.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "plugins/narrative/stages/LayeredStory.hpp"
#include "plugins/narrative/stages/LayeredTimeline.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"
#include "runtime/Layered2DCommands.hpp"
#include "runtime/LuaDataset.hpp"

#include <algorithm>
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
    auto adjusted = *scene;
    adjusted.items.front().rect[0] += 11;
    adjusted.ambient[1] *= .5F;
    adjusted.particles.front().speed += 1;
    require(sameLayeredBindings(*scene, adjusted), "Uniform edits changed GPU resource identity");
    const auto incompatible = [&](auto edit) {
        auto next = adjusted;
        edit(next);
        require(!sameLayeredBindings(*scene, next), "Changed texture binding or particle capacity was reused");
    };
    incompatible([](auto& s) { ++s.particles.front().count; });
    incompatible([](auto& s) { s.particles.pop_back(); });
    incompatible([](auto& s) { s.items.front().variants.push_back("one.png"); });
    incompatible([](auto& s) { s.items.front().normal = "one.png"; });
    incompatible([](auto& s) { s.items.front().mask = "one.png"; });
    incompatible([](auto& s) { std::swap(s.items[0], s.items[1]); });
    incompatible([](auto& s) { s.rules.clear(); });
    incompatible([](auto& s) { s.ui = "other.rml"; });
    std::ifstream stream(root / "story.azluadata");
    const auto data = Json::parse(stream).at("value");
    story::StoryDocument doc(data, story::layeredStory(scene));
    require(doc.nodes().size() == 3 && doc.nodes()[1].id == "signal" &&
            doc.nodes()[1].chapter == "station" && doc.nodes()[1].fragment == "platform" &&
            doc.speaker(doc.node("signal")) == "Nia", "Outline order or speaker was lost");
    std::size_t remaining = lua_data::dataValues;
    const auto reopened = lua_data::parseDataset(story::source::encode(doc.value(),true), remaining);
    require(reopened == data, "Reopening changed authored story data");

    auto book = data;
    book["player"] = {{"title", "Last train"}, {"pageSize", 6}};
    book["saveSlots"] = 30;
    book["gallery"][1]["entity"] = "last-train";
    book["gallery"].push_back({{"id","signal-scene"}, {"type","scene"}, {"asset","assets:/town.png"},
                               {"node","signal"}, {"unlock","signal"}});
    book["gallery"].push_back({{"id","platform-scene"}, {"type","scene"}, {"asset","assets:/town.png"},
                               {"sequence",Json::array({"pan","quiet","signal"})}});
    auto& routes = book["nodes"][0]["choices"];
    for (int i = 0; i < 10; ++i) routes.push_back({{"text", "Another track"}, {"next","quiet"}});
    book["player"]["blip"] = {{"entity","key"}, {"volume", .1}, {"interval", .06}};
    book["nodes"][0]["audio"] = Json::array({Json{{"entity","line"}, {"volume",1.},
                                                 {"duration",2.7}, {"channel","voice"}}});
    book["cast"]["guide"]["mouth"] = {{"expression","talk"}, {"threshold",.015},
                                      {"peakExpression","smile"}, {"peak",.09}};
    book["player"]["richText"]=true;
    book["player"]["trailer"]={{"asset","assets:/opening.mp4"}};
    book["nodes"][0]["text"]="[ruby=clue]线索[/ruby][pause=0.25]{clues}";
    book["localization"]={{"source","zh-CN"},{"languages",Json::array({
        Json{{"id","zh-CN"},{"name","简体中文"}}, Json{{"id","en"},{"name","English"},{"table","en"}}})}};
    story::StoryDocument multi(book, story::layeredStory(scene));
    const auto id=book.at("nodes").at(0).at("id").get<std::string>();
    require(std::abs(multi.textEnd(id)-(.25+3./book.at("charactersPerSecond").get<double>()))<1.e-9,
            "Caption clock counted ruby markup or dropped a pause");
    remaining = lua_data::dataValues;
    require(lua_data::parseDataset(story::source::encode(multi.value(),true), remaining) == book, "Player data or long choices changed");
    const auto invalidBook = [&](auto edit) {
        auto draft = book;
        edit(draft);
        reject([&]{ story::StoryDocument invalid(draft, story::layeredStory(scene)); }, "Invalid player document was accepted");
    };
    invalidBook([](auto& d) { d["player"]["pageSize"] = 0; });
    invalidBook([](auto& d) { d["nodes"][0]["text"] = "[b]open"; });
    invalidBook([](auto& d) { d["nodes"][0]["choices"][0]["text"] = "[b]open"; });
    invalidBook([](auto& d) { d["player"]["trailer"]["asset"] = "assets:/../bad.mp4"; });
    invalidBook([](auto& d) { d["localization"]["languages"][1]["id"]="zh-CN"; });
    invalidBook([](auto& d) { d["defaultSaveSlot"] = 31; });
    invalidBook([](auto& d) { d["gallery"][2]["node"] = "missing"; });
    invalidBook([](auto& d) { d["gallery"][3]["sequence"][1] = "missing"; });
    invalidBook([](auto& d) { d["gallery"][3]["node"] = "signal"; });
    invalidBook([](auto& d) { d["gallery"][3]["sequence"] = Json::array(); });
    invalidBook([](auto& d) { d["gallery"][3]["type"] = "cg"; });
    invalidBook([](auto& d) { d["gallery"][1].erase("entity"); });
    invalidBook([](auto& d) { d["choiceSlots"] = 4; });
    invalidBook([](auto& d) { d["cast"]["guide"]["mouth"]["peak"] = .001; });
    invalidBook([](auto& d) { d["player"]["blip"]["interval"] = 0; });
    invalidBook([](auto& d) { d["nodes"][0]["audio"][0]["duration"] = -1; });

    StorySequencePreview preview;
    preview.load(scene, reopened);
    require(preview.nodes().at(1).id == "signal", "Workbench did not use chapter order");
    preview.seek({"pan", .25});
    const auto first = preview.frame();
    require(first->camera[0] == 12.5F && first->lightVectors.at(0)[0] == 260 &&
            first->poses.at("face").variant == 2 && first->poses.at("coat").opacity == 1 &&
            first->poses.at("lamp").opacity == .12F,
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
            lit.post.lensRain == .55F && lit.poses.at("lamp").opacity == 1, "A seek must sample the requested node without an incoming transition");
    preview.seek({"signal", .78});
    const auto timelineFrame = preview.frame();
    require(timelineFrame->camera == std::array<float, 2>{9.F,3.F} && timelineFrame->poses.at("face").variant == 2 &&
            timelineFrame->poses.at("coat").offset == timelineFrame->poses.at("face").offset &&
            timelineFrame->poses.at("face").scale > 1.025F, "Timeline layers failed to sample together");
    const auto cues = preview.describe().at("current").at("audio");
    require(cues.contains("signal-relay") && cues.contains("last-train"), "Missing timed audio");
    preview.seek({"signal", .2});
    require(preview.describe().at("current").at("audio").empty(), "Audio cue fired early");
    preview.seek({"signal", .78});
    require(preview.frame()->camera == timelineFrame->camera && preview.frame()->poses.at("face").offset ==
            timelineFrame->poses.at("face").offset, "Timeline backward seek drift");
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
    invalid("/presets/unused", Json::array({Json::array({"reset"}), Json::array({"regions"})}));
    invalid("/hotspots/0/source", "missing");
    invalid("/hotspots/0/node", "missing");
    invalid("/hotspots/0/layer", "missing");
    invalid("/hotspots/0/rect", {0, 0, 0, 50});
    invalid("/hotspots/0/rect", {-1, 0, 3, 50});
    invalid("/hotspots/0/rect", {638, 16, 3, 50});
    invalid("/hotspots/1/id", "inspect-beacon");
    invalid("/hotspots/0/when/clues", {{"op","+="},{"value",1}});
    invalid("/hotspots/0/when/lit", {{"op",">"},{"value",false}});
    invalid("/hotspots/0/set/clues", {{"op","=="},{"value",1}});
    invalid("/hotspots/0/set/lit", {{"op","-="},{"value",true}});
    invalid("/hotspots/0/when/ghost", 2);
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
    // Pose rows may be inserted before post effects. Locate the boolean
    // command by name so changing a numeric ripple to 1 stays a valid edit.
    const auto& dusk = data.at("presets").at("dusk");
    const auto weather = std::find_if(dusk.begin(), dusk.end(), [](const auto& row) {
        return row.at(0) == "lensWeatherFirst";
    });
    require(weather != dusk.end() && weather->at(1).is_boolean(), "Missing lens weather switch");
    const auto switchPath = "/presets/dusk/" + std::to_string(weather - dusk.begin()) + "/1";
    invalid(switchPath.c_str(), 1);
    invalid("/nodes/2/audio", Json::array({{{"volume", 3}, {"entity", "bus"}}}));
    invalid("/nodes/2/audio/0/start", -1);
    invalid("/nodes/2/timeline/camera/1/time", .6);
    invalid("/nodes/2/timeline/camera/1/ease", "invalid");
    invalid("/nodes/2/timeline/pose/0/opacity", 1.1);
    invalid("/nodes/2/timeline/pose/0/actor", "absent");
    invalid("/nodes/2/timeline/expression/1/expression", "missing");
    invalid("/nodes/2/timeline/expression/1/time", .3);
    invalid("/nodes/2/transitionEffect/kind", "wipe");
    invalid("/nodes/2/transitionEffect/rule", "unlisted.png");
    invalid("/nodes/2/transitionEffect/softness", 0);
    invalid("/nodes/2/transitionEffect/start", 86400);

    Layered2DState hit;
    const Json regions = Json::parse(R"([["reset"],["camera",80,5],["zoom",1.25],
        ["projection",4,-2,0.4],["pose","beacon",15,-2,1,1.2,0],
        ["regions",["inspect","<Lamp>",534,72,80,122,"beacon"]]])");
    applyLayered2DCommands(*scene,hit,regions);
    const auto projection = Layered2DProjection::make(*scene, hit, {1220,720}, "beacon");
    const auto rect = projection.project(hit.regions.at(0).rect);
    const auto originalPoint = projection.unproject({rect[0], rect[1]});
    require(std::abs(originalPoint[0]-534)<.001F && std::abs(originalPoint[1]-72)<.001F &&
            std::abs(rect[2]-240)<.001F && projection.visible, "Hotspot inverse projection drift");
    require(std::abs(rect[0] - (610.F + 2.5F*(534-8+15-80-4*.51F-320)))<.001F,
            "Hotspot lost camera, depth projection or actor pivot");
    hit.poses.at("beacon").opacity = 0;
    require(!Layered2DProjection::make(*scene, hit, {1220,720}, "beacon").visible, "Hidden hotspot");
    for (const auto& field : {0,2,4,6}) {
        auto bad = regions;
        bad[1][1] = 100;
        bad[5][1][field] = field == 0 || field == 6 ? Json("not.a.layer") : Json(-5);
        reject([&]{ applyLayered2DCommands(*scene,hit,bad); }, "Invalid region accepted");
        require(hit.camera[0] == 80 && hit.regions.at(0).id == "inspect", "Region command partially committed");
    }
    auto duplicateRegion = regions;
    duplicateRegion[5].push_back(regions[5][1]);
    reject([&]{ applyLayered2DCommands(*scene,hit,duplicateRegion); }, "Duplicate region accepted");
    auto renderOnly = *scene;
    renderOnly.ui.clear();
    reject([&]{ applyLayered2DCommands(renderOnly,hit,regions); }, "A render-only scene accepted pointer targets");
    require(hit.regions.size() == 1 && hit.poses.at("beacon").opacity == 0,
            "A region without a host mutated the active frame");
    applyLayered2DCommands(renderOnly,hit,Json::array({Json::array({"regions"})}));
    require(hit.regions.empty() && hit.camera[0] == 80, "Clearing regions changed the camera");
    applyLayered2DCommands(*scene,hit,regions);
    applyLayered2DCommands(*scene,hit,Json::array({{"reset"}}));
    require(hit.regions.empty(), "Stale regions survived reset");

    auto converted = data;
    auto& pan = converted.at("nodes").at(0);
    const auto camera = story::laneKeys(pan, "camera", "",&story::layeredTracks());
    require(camera.size() == 2 && camera[1]["ease"] == "smooth", "Authored camera segments not editable");
    story::editTimeline(pan, {{"lane","camera"},{"action","set"},{"index",1},{"key",camera[1]}},&story::layeredTracks());
    require(pan.at("tracks").size() == 1 && pan.at("tracks")[0]["from"][0] == "light", "Lost unrelated track");
    story::StoryDocument migrated(converted, story::layeredStory(scene));
    for (double t : {0., .1, .25, .5, .8, 1.}) require(migrated.sample("pan", t) == doc.sample("pan", t),
        "Camera conversion changed interpolation");
    story::editTimeline(pan, {{"lane","camera"},{"action","add"},{"key",{{"time",2.},{"offset",{90,2}}}}},&story::layeredTracks());
    story::StoryDocument extended(converted, story::layeredStory(scene));
    require(extended.nodes().front().duration == 2., "Last key missing from ruler extent");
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

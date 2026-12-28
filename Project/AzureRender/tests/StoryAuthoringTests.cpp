#include "editor/EditorContext.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "editor/story/TimelineAudition.hpp"
#include "editor/EditorSession.hpp"
#include "assets/Scene2D.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "runtime/LuaDataset.hpp"

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

Json readStory(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::size_t remaining = lua_data::dataValues;
    std::stringstream bytes;
    bytes << stream.rdbuf();
    return lua_data::parseDataset(bytes.str(), remaining);
}
}

int main(int argc, char** argv) try {
    require(argc == 2, "Expected the visual novel fixture directory");
    const auto fixture = std::filesystem::u8path(argv[1]);
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::u8path(std::string(u8"车站剧本-") + newDocumentIdentity());
    std::filesystem::copy(fixture, root, std::filesystem::copy_options::recursive);
    const auto project = root / "project.azureproject";
    const auto storyPath = root / "assets" / "story.azluadata";
    std::filesystem::create_directories(root / "config");
    std::ofstream(root / "config" / "workbench-presets.json") << R"({
  "schemaVersion": 1,
  "drafts": [{"name": "Gold Draft", "values": {
    "layeredLight": 1.0, "bloomStrength": 0.9, "bloomThreshold": 0.5,
    "bloomSoftKnee": 0.4, "lutContribution": 0.8, "lensRain": 0.3,
    "lensRipple": 0.2, "lensRadius": 1.2, "lensWeatherFirst": true
  }}]
})";
    const auto original = readStory(storyPath);
    {
        auto context = EditorContext::openProject(project);
        EditorSession session(context);
        const auto description = session.edit("story.describe");
        require(description && description.value.at("bound").get<bool>() && description.value.at("document").at("nodes").size() == 3,
                "Story description did not expose the authored outline");
        auto& sequence = session.workbenchPresets().sequence();
        sequence.load(Scene2D::load(root / "assets" / "platform.azure2d").layers(),original);
        sequence.seek({"signal",.78});
        {
            const auto relay = story::timelineClip(*context, "signal-relay");
            const auto score = story::timelineClip(*context, "last-train");
            require(relay.at("length") == .24 && score.at("length") == 4.8, "Incorrect audio lane length");
            for (const auto* clip : {&relay, &score}) {
                const auto& peaks = clip->at("peaks");
                require(peaks.size() == 384 && *std::max_element(peaks.begin(), peaks.end()) > .01 &&
                        *std::min_element(peaks.begin(), peaks.end()) < .01,
                        "Audio lane must reflect the actual source envelope");
            }
            story::TimelineAudition transport(*context, original.at("nodes").at(2), false);
            require(transport.present(.42) == 0 && transport.energy() == 0, "Audio started before the cue");
            require(transport.present(.43) == 1 && transport.present(.50) == 0 && transport.energy() > .001,
                    "Timeline did not mix the source or retriggered the active cue");
            require(transport.present(.2) == 0 && transport.present(.45) == 1, "Audition skipped a backward seek");
            require(transport.present(.3) == 0 && transport.present(.95) == 1,
                    "Audition must seek into the score and skip the finished effect");
            require(transport.present(.15) == 0 && transport.present(6) == 0, "Audition restarted a finished score");
        }
        const auto key = Json{{"node","signal"},{"lane","camera"},{"action","move"},{"index",1},{"time",.9}};
        require(bool(session.edit("story.timeline.key", key)), "Timeline operation rejected");
        const auto moved = sequence.frame()->camera;
        require(moved[0] < 9 && readStory(storyPath)["nodes"][2]["timeline"]["camera"][1]["time"] == .9,
                "Moving the key left a stale preview or file");
        require(bool(session.edit("history.undo")) && sequence.frame()->camera[0] == 9 && readStory(storyPath) == original,
                "Undo changed the file without restoring the sample");
        require(bool(session.edit("history.redo")) && sequence.frame()->camera == moved, "Redo lost edited sample");
        auto stale = key;
        stale["expected"] = original["nodes"][2]["timeline"]["camera"][1];
        stale["time"] = .67;
        require(!session.edit("story.timeline.key", stale) && sequence.frame()->camera == moved &&
                readStory(storyPath)["nodes"][2]["timeline"]["camera"][1]["time"] == .9,
                "A stale gesture overwrote a newer key");
        auto bad = key;
        bad["time"] = 1.;
        require(!session.edit("story.timeline.key", bad) && sequence.frame()->camera == moved,
                "Duplicate key changed live data");
        require(bool(session.edit("history.undo")) && readStory(storyPath) == original, "Invalid edit entered history");
        const auto firstRegion = original.at("hotspots").at(0);
        auto shiftedRegion = firstRegion;
        shiftedRegion["rect"] = {40,70,130,60};
        const Json gesture = {{"action","set"}, {"id","inspect-beacon"}, {"expected",firstRegion}, {"value",shiftedRegion}};
        require(bool(session.edit("story.hotspot.edit", gesture)), "Cannot move hotspot");
        require(!session.edit("story.hotspot.edit", gesture) && readStory(storyPath)["hotspots"][0] == shiftedRegion,
                "Stale drag overwrote another edit");
        require(!session.edit("variable-remove", {{"id","clues"}}), "Removed referenced variable");
        require(bool(session.edit("history.undo")) && readStory(storyPath) == original, "Hotspot undo leaked");
        Json extra = firstRegion;
        extra["id"] = "exit";
        require(bool(session.edit("story.hotspot.edit", {{"action","add"}, {"id","exit"}, {"value",extra}})),
                "Hotspot creation failed");
        require(!session.edit("story.hotspot.edit", {{"action","add"}, {"id","exit"}, {"value",extra}}),
                "Duplicate hotspot identifier");
        require(bool(session.edit("story.hotspot.edit", {{"action","remove"}, {"id","exit"}, {"expected",extra}})) &&
                readStory(storyPath)["hotspots"] == original["hotspots"], "Removing wrong hotspot");
        require(bool(session.edit("history.undo")) && bool(session.edit("history.undo")) && readStory(storyPath) == original,
                "Undo after deletion lost previous revision");
        const auto changed = session.edit("story.node.patch", {
            {"node", "signal"}, {"field", "text"}, {"value", "Here it is, editor."}});
        require(static_cast<bool>(changed), "Story text patch was rejected");
        require(readStory(storyPath).at("nodes").at(2).at("text") == "Here it is, editor.",
                "Story text patch was not persisted");
        const auto sceneSteps = context->undoCount();
        require(bool(session.edit("document.save")) && context->canUndo() && context->undoCount() == sceneSteps,
                "Level saves must preserve file history without creating a scene edit");
        require(static_cast<bool>(session.edit("history.undo")), "Story patch undo failed");
        require(readStory(storyPath) == original, "Story undo did not restore authored bytes");
        require(bool(session.edit("document.save")) && context->canRedo(), "Level save lost story redo");
        require(static_cast<bool>(session.edit("history.redo")), "Story patch redo failed");
        require(readStory(storyPath).at("nodes").at(2).at("text") == "Here it is, editor.",
                "Story redo did not restore the patch");

        require(static_cast<bool>(session.edit("story.node.insert", {
            {"id", "draft"}, {"after", "pan"}, {"speakerActor", "guide"},
            {"text", "Draft line"}, {"duration", 1.0}, {"preset", "dusk"}})),
                "Story node insertion was rejected");
        require(readStory(storyPath).at("nodes").size() == 4, "Story node insertion was not persisted");
        require(bool(session.edit("document.save")) && bool(session.edit("history.undo")) &&
                readStory(storyPath).at("nodes").size() == 3 && bool(session.edit("history.redo")) &&
                readStory(storyPath).at("nodes").size() == 4, "Node edits must survive level saves");
        require(static_cast<bool>(session.edit("story.node.patch", {
            {"node", "draft"}, {"field", "choiceAdd"}, {"value", {{"text", "Continue"}, {"next", "signal"},
            {"when", {{"lit", false}}}, {"set", {{"lit", true}}}}}})), "Story choice insertion was rejected");
        require(static_cast<bool>(session.edit("story.node.pose.patch", {
            {"node", "signal"}, {"actor", "guide"}, {"value", {{"offset", {18, -4}}, {"scale", 1.1}}}})),
                "Story pose patch was rejected");
        const auto posed = readStory(storyPath);
        require(bool(session.edit("document.save")) && bool(session.edit("history.undo")) &&
                readStory(storyPath) != posed && bool(session.edit("history.redo")) &&
                readStory(storyPath) == posed, "Actor edits must survive level saves");
        auto edited = readStory(storyPath);
        require(edited.at("nodes").at(1).at("id") == "draft", "Story insertion order was not persisted");
        require(edited.at("nodes").at(1).at("choices").at(0).at("when").at("lit") == false,
                "Story choice condition was not persisted");
        const auto signal = std::find_if(edited.at("nodes").begin(), edited.at("nodes").end(),
            [](const auto& node) { return node.at("id") == "signal"; });
        require(signal != edited.at("nodes").end() && signal->at("actors").at(0).at("scale") == 1.1,
                "Story pose scale was not persisted");
        require(static_cast<bool>(session.edit("story.node.bind-draft", {
            {"node", "signal"}, {"draft", "Gold Draft"}})), "Workbench Draft binding was rejected");
        edited = readStory(storyPath);
        require(edited.at("nodes").at(3).at("preset") == "Gold Draft" && edited.at("presets").at("Gold Draft").size() >= 4,
                "Workbench Draft was not bound to the Story preset");
        require(static_cast<bool>(session.edit("story.node.patch", {
            {"node", "draft"}, {"field", "audioCue"},
            {"value", {{"entity", "station-hum"}, {"volume", 0.6}, {"fadeSeconds", 0.5}}}})),
                "Story audio cue patch was rejected");
        edited = readStory(storyPath);
        const auto draft = std::find_if(edited.at("nodes").begin(), edited.at("nodes").end(),
            [](const auto& node) { return node.at("id") == "draft"; });
        require(draft != edited.at("nodes").end() && draft->at("audio").at(0).at("fadeSeconds") == 0.5,
                "Story audio fade was not persisted");
        require(static_cast<bool>(session.edit("story.node.reorder", {{"node", "draft"}})),
                "Story node reorder was rejected");
        require(static_cast<bool>(session.edit("story.node.delete", {{"node", "draft"}})),
                "Story node deletion was rejected");
        const auto beforePlay = readStory(storyPath);
        require(static_cast<bool>(session.playStoryPreview("signal")), "Story current-node play was rejected");
        require(readStory(storyPath).contains("preview"), "Story current-node play did not set a preview override");
        require(static_cast<bool>(session.execute(EditorCommand::Stop)), "Story current-node stop failed");
        require(readStory(storyPath) == beforePlay, "Story current-node stop did not restore authored bytes");
        require(readStory(storyPath).at("nodes").size() == 3, "Story node deletion was not persisted");
    }
    {
        auto context = EditorContext::openProject(project);
        EditorSession session(context);
        const auto set = root / "assets" / "story.azlualibs";
        auto manifest = Json::parse(std::ifstream(set));
        manifest["tables"][0]["name"] = "dialogue";
        std::ofstream(set) << manifest;
        const auto absent = session.edit("story.describe");
        require(absent && !absent.value.at("bound").get<bool>() && !absent.value.contains("document") &&
                session.lastError().empty(), "An unbound writing panel reported a project error");
        require(!session.edit("story.node.delete", {{"node", "pan"}}),
                "An unbound story accepted a mutation");
        manifest["tables"][0] = {{"name", "story"}, {"asset", "assets:/missing.azluadata"}};
        std::ofstream(set) << manifest;
        require(!session.edit("story.describe"), "A missing declared story was treated as unbound");
    }
    std::filesystem::remove_all(root);
    std::cout << "Story writing patch, validation, undo, redo and reopen passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

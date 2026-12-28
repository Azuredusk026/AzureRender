#include "editor/EditorContext.hpp"
#include "editor/EditorSession.hpp"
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
    const auto root = std::filesystem::temp_directory_path() / "AzureRenderStoryAuthoringFixture";
    std::filesystem::remove_all(root);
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
        require(description && description.value.at("document").at("nodes").size() == 3,
                "Story description did not expose the authored outline");
        const auto changed = session.edit("story.node.patch", {
            {"node", "signal"}, {"field", "text"}, {"value", "Here it is, editor."}});
        require(static_cast<bool>(changed), "Story text patch was rejected");
        require(readStory(storyPath).at("nodes").at(2).at("text") == "Here it is, editor.",
                "Story text patch was not persisted");
        require(static_cast<bool>(session.edit("history.undo")), "Story patch undo failed");
        require(readStory(storyPath) == original, "Story undo did not restore authored bytes");
        require(static_cast<bool>(session.edit("history.redo")), "Story patch redo failed");
        require(readStory(storyPath).at("nodes").at(2).at("text") == "Here it is, editor.",
                "Story redo did not restore the patch");

        require(static_cast<bool>(session.edit("story.node.insert", {
            {"id", "draft"}, {"after", "pan"}, {"speakerActor", "guide"},
            {"text", "Draft line"}, {"duration", 1.0}, {"preset", "dusk"}})),
                "Story node insertion was rejected");
        require(readStory(storyPath).at("nodes").size() == 4, "Story node insertion was not persisted");
        require(static_cast<bool>(session.edit("story.node.patch", {
            {"node", "draft"}, {"field", "choiceAdd"}, {"value", {{"text", "Continue"}, {"next", "signal"},
            {"when", {{"lit", false}}}, {"set", {{"lit", true}}}}}})), "Story choice insertion was rejected");
        require(static_cast<bool>(session.edit("story.node.pose.patch", {
            {"node", "signal"}, {"actor", "guide"}, {"value", {{"offset", {18, -4}}, {"scale", 1.1}}}})),
                "Story pose patch was rejected");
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
    std::filesystem::remove_all(root);
    std::cout << "Story writing patch, validation, undo, redo and reopen passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

#include "editor/EditorContext.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/LuaDataset.hpp"

#include <filesystem>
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
    }
    std::filesystem::remove_all(root);
    std::cout << "Story writing patch, validation, undo, redo and reopen passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

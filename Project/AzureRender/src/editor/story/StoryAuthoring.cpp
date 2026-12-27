#include "editor/story/StoryAuthoring.hpp"

#include "assets/Scene2D.hpp"
#include "editor/EditorContext.hpp"
#include "editor/workbench/LayeredSequencePreview.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

std::string readFile(const std::filesystem::path& path, std::size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > limit)
        throw std::invalid_argument("Story source is missing or oversized");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), size) || file.bad())
        throw std::invalid_argument("Story source changed while reading");
    return bytes;
}

Json readJson(const std::filesystem::path& path, std::size_t limit) {
    return Json::parse(readFile(path, limit));
}

std::filesystem::path mounted(const EditorContext& context, const std::string& reference) {
    if (reference.empty() || reference.find(":/") == std::string::npos)
        throw std::invalid_argument("Story asset requires a mounted reference");
    return context.assets().resolveReference(reference);
}

std::shared_ptr<const Layered2DScene> layeredScene(const EditorContext& context) {
    for (const auto& node : context.scene().nodes) {
        const auto ui = context.componentData(node.id, "azure.game-ui");
        if (!ui.is_object() || !ui.value("enabled", true) || ui.value("asset", "").empty()) continue;
        const auto path = mounted(context, ui.at("asset").get<std::string>());
        if (path.extension() != ".azure2d") continue;
        return Scene2D::load(path).layers();
    }
    throw std::invalid_argument("Story editing requires a layered 2D scene");
}

StorySource findSource(const EditorContext& context) {
    for (const auto& node : context.scene().nodes) {
        const auto script = context.componentData(node.id, "azure.script");
        if (!script.is_object() || !script.value("enabled", true)) continue;
        const auto manifestReference = script.value("librarySet", std::string{});
        if (manifestReference.empty()) continue;
        const auto manifestPath = mounted(context, manifestReference);
        const auto set = parseLuaLibrarySet(readJson(manifestPath, 1024 * 1024));
        for (const auto& table : set.tables) {
            if (table.name != "story") continue;
            const auto path = mounted(context, table.asset);
            const auto wrapper = readJson(path, lua_data::dataBudget + 1024);
            std::size_t remaining = lua_data::dataValues;
            const auto value = lua_data::parseDataset(readFile(path, lua_data::dataBudget + 1024), remaining);
            return {path, wrapper, value};
        }
    }
    throw std::invalid_argument("The project has no Story data table");
}

void writeSource(const StorySource& source, const Json& value) {
    auto wrapper = source.wrapper;
    wrapper["schemaVersion"] = 1;
    wrapper["value"] = value;
    const auto pending = source.path.string() + ".pending";
    {
        std::ofstream file(pending, std::ios::binary | std::ios::trunc);
        if (!file) throw std::runtime_error("Cannot open Story source for writing");
        file << wrapper.dump(2) << '\n';
        if (!file) throw std::runtime_error("Cannot write Story source");
    }
    std::filesystem::copy_file(pending, source.path,
        std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(pending);
}

Json& choice(Json& node, const Json& parameters) {
    const auto index = parameters.at("choice").get<std::size_t>();
    if (!node.contains("choices") || !node.at("choices").is_array() || index >= node.at("choices").size())
        throw std::invalid_argument("Unknown story choice");
    return node.at("choices").at(index);
}

void patch(Json& document, const Json& parameters) {
    const auto id = parameters.at("node").get<std::string>();
    auto& nodes = document.at("nodes");
    const auto found = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.value("id", std::string{}) == id; });
    if (found == nodes.end()) throw std::invalid_argument("Unknown story node: " + id);
    auto& node = *found;
    const auto field = parameters.at("field").get<std::string>();
    const auto& value = parameters.at("value");
    if (field == "text" || field == "speaker" || field == "speakerActor" || field == "preset" || field == "theme") {
        if (!value.is_string()) throw std::invalid_argument("Story text fields require a string");
        if (field == "speaker") { node["speaker"] = value; node.erase("speakerActor"); }
        else if (field == "speakerActor") { node["speakerActor"] = value; node.erase("speaker"); }
        else node[field] = value;
        return;
    }
    if (field == "expression") {
        if (!value.is_string() || !node.contains("actors") || !node.at("actors").is_array() || node.at("actors").empty())
            throw std::invalid_argument("Expression editing requires an actor placement");
        auto& actors = node.at("actors");
        const auto actor = parameters.value("actor", actors.front().value("actor", std::string{}));
        const auto placed = std::find_if(actors.begin(), actors.end(),
            [&](const auto& item) { return item.value("actor", std::string{}) == actor; });
        if (placed == actors.end()) throw std::invalid_argument("Unknown actor placement");
        (*placed)["expression"] = value;
        return;
    }
    if (field == "transition") {
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < 0 || value.get<double>() > 86400)
            throw std::invalid_argument("Transition must be between 0 and 86400 seconds");
        node[field] = value;
        return;
    }
    if (field == "choiceText" || field == "choiceNext" || field == "choiceLink" || field == "choiceWhen" || field == "choiceSet") {
        auto selected = choice(node, parameters);
        if (field == "choiceText") {
            if (!value.is_string()) throw std::invalid_argument("Choice text requires a string");
            selected["text"] = value;
        } else if (field == "choiceNext" || field == "choiceLink") {
            if (!value.is_string() || value.get<std::string>().empty()) throw std::invalid_argument("Choice target requires a string");
            selected[field == "choiceNext" ? "next" : "link"] = value;
            selected.erase(field == "choiceNext" ? "link" : "next");
        } else {
            if (!value.is_object()) throw std::invalid_argument("Choice conditions require an object");
            selected[field == "choiceWhen" ? "when" : "set"] = value;
        }
        return;
    }
    throw std::invalid_argument("Unknown Story writing field: " + field);
}

void restoreBytes(const std::filesystem::path& path, const std::string& bytes, EditorContext& context) {
    const auto pending = path.string() + ".pending";
    {
        std::ofstream file(pending, std::ios::binary | std::ios::trunc);
        if (!file) throw std::runtime_error("Cannot restore Story source");
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!file) throw std::runtime_error("Cannot restore Story source");
    }
    std::filesystem::copy_file(pending, path, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(pending);
    context.notifyAssetVersionChanged();
}
} // namespace

StorySource loadSource(const EditorContext& context) {
    if (!context.isProject()) throw std::invalid_argument("Story editing requires a project");
    return findSource(context);
}

Json describeSource(const EditorContext& context) {
    const auto source = findSource(context);
    return {{"path", source.path.u8string()}, {"document", source.value}};
}

Json patchNode(EditorContext& context, WorkbenchPresetService& workbench, const Json& parameters) {
    const auto source = findSource(context);
    auto candidate = source.value;
    patch(candidate, parameters);
    StoryDocument validated(candidate, *layeredScene(context));
    writeSource(source, candidate);
    context.notifyAssetVersionChanged();
    if (workbench.sequence().scene()) {
        workbench.sequence().reload(std::move(candidate));
    }
    return {{"node", parameters.at("node")}, {"field", parameters.at("field")},
            {"revision", validated.value().value("revision", 0)}};
}

std::function<void()> checkpoint(EditorContext& context) {
    const auto source = findSource(context);
    const auto bytes = readFile(source.path, lua_data::dataBudget + 1024);
    return [&context, path = source.path, bytes] { restoreBytes(path, bytes, context); };
}
} // namespace azurerender::story

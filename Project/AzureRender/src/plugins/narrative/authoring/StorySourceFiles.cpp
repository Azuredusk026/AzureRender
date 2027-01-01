#include "plugins/narrative/authoring/StorySourceFiles.hpp"

#include "editor/EditorContext.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "foundation/NativeFilePath.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"
#include "plugins/narrative/stages/StoryAsset.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace azurerender::story::source {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

fs::path mounted(const EditorContext& context, const std::string& reference) {
    if (reference.empty() || reference.find(":/") == std::string::npos)
        throw std::invalid_argument("Story asset requires a mounted reference");
    return context.assets().resolveReference(reference);
}

bool same(const Bytes& a, const Bytes& b) noexcept {
    return a == b || (a && b && *a == *b);
}
} // namespace

bool Files::operator==(const Files& other) const noexcept {
    return binding==other.binding && same(table,other.table) && same(layers,other.layers) &&
           same(manifest,other.manifest) && same(commands,other.commands) && same(stage,other.stage) &&
           same(gameplay,other.gameplay) && modules.size()==other.modules.size() &&
           std::equal(modules.begin(),modules.end(),other.modules.begin(),same);
}

Binding resolve(const EditorContext& context, const std::string& asset) {
    Binding result;
    if (!context.isProject()) return result;
    if (!asset.empty()) {
        const auto& record = storyRecord(context.assets(), asset);
        result.asset = record.id;
        result.reference = record.virtualPath;
        result.table = record.path;
        return result;
    }
    for (const auto& node : context.scene().nodes) {
        if (result.view.empty()) {
            const auto ui = context.componentData(node.id, "azure.game-ui");
            if (ui.is_object() && ui.value("enabled", true) && !ui.value("asset", "").empty()) {
                const auto reference = ui.at("asset").get<std::string>();
                const auto path = mounted(context, reference);
                result.view = path;
                if (path.extension() == ".azure2d") {
                    result.layers = path;
                    result.layersReference = reference;
                }
            }
        }
        if (!result.table.empty()) continue;
        const auto script = context.componentData(node.id, "azure.script");
        if (!script.is_object() || !script.value("enabled", true)) continue;
        const auto manifest = script.value("librarySet", "");
        if (manifest.empty()) continue;
        const auto path = mounted(context, manifest);
        if (path.extension() != kLuaLibrarySetExtension) throw std::invalid_argument("Invalid library set extension");
        const auto set = parseLuaLibrarySet(Json::parse(*readStoryBytes(path, 1024 * 1024)));
        for (const auto& table : set.tables) {
            if (table.name != "story") continue;
            result.manifest = {manifest,path};
            const std::map<std::string,Module*> bindings{
                {"narrativeStage",&result.stage},{"narrativeCommands",&result.commands},
                {"narrativeGameplay",&result.gameplay}};
            for (const auto& catalog : set.tables) {
                const auto it = bindings.find(catalog.name);
                if (it == bindings.end()) continue;
                if (!catalog.modules.empty() || catalog.asset == table.asset)
                    throw std::invalid_argument("Expected a separate binding table without chapters");
                auto& target = *it->second;
                target = {catalog.asset,mounted(context,catalog.asset)};
                if (target.path.extension() != kLuaDataExtension)
                    throw std::invalid_argument("Invalid binding table extension");
            }
            result.reference = table.asset;
            for (const auto& file : table.modules)
                result.modules.push_back({file,mounted(context,file)});
            result.table = mounted(context, table.asset);
            if (result.table.extension() != kLuaDataExtension) throw std::invalid_argument("Invalid story extension");
            break;
        }
    }
    if (!result.gameplay.path.empty() && result.stage.path.empty())
        throw std::invalid_argument("Gameplay bindings require a stage program");
    if (!result.table.empty() && result.layers.empty() && result.stage.path.empty())
        throw std::invalid_argument("Bind a stage or a layered scene to this story");
    return result;
}

Files read(Binding binding, const Files* previous) {
    Files result{std::move(binding)};
    if (previous && !(previous->binding == result.binding)) previous = nullptr;
    if (!result.binding.table.empty()) {
        if (!result.binding.manifest.path.empty())
            result.manifest = readStoryBytes(result.binding.manifest.path,1024*1024,previous ? previous->manifest : nullptr);
        result.table = readStoryBytes(result.binding.table,lua_data::dataBudget,previous ? previous->table : nullptr);
        if (!result.binding.stage.path.empty())
            result.stage = readStoryBytes(result.binding.stage.path,1024*1024,previous ? previous->stage : nullptr);
        if (!result.binding.gameplay.path.empty())
            result.gameplay = readStoryBytes(result.binding.gameplay.path,1024*1024,previous ? previous->gameplay : nullptr);
        if (!result.binding.commands.path.empty())
            result.commands = readStoryBytes(result.binding.commands.path,1024*1024,previous ? previous->commands : nullptr);
        std::size_t remaining = lua_data::moduleBudget;
        for (const auto& module : result.binding.modules) {
            const auto index=result.modules.size();
            auto bytes=readStoryBytes(module.path,(std::min)(remaining,lua_data::dataBudget),
                                 previous ? previous->modules.at(index) : nullptr);
            remaining-=bytes->size();
            result.modules.push_back(std::move(bytes));
        }
    }
    if (!result.binding.layers.empty())
        result.layers = readStoryBytes(result.binding.layers, sceneByteLimit, previous ? previous->layers : nullptr);
    return result;
}

std::shared_ptr<const narrative::NarrativeCommandRegistry> commandCatalog(const Files& files) {
    if (!files.binding.asset.empty()) return assetCommands();
    if (!files.commands) return {};
    try {
        return std::make_shared<const narrative::NarrativeCommandRegistry>(parse(*files.commands));
    } catch (const std::exception& error) {
        throw std::invalid_argument(files.binding.commands.reference + ": " + error.what());
    }
}

Bytes readSkin(const fs::path& directory, const std::string& name) {
    // The scene loader has validated the relative reference. Also reject
    // directory junctions that would make a local reference leave the scene.
    const auto path=directory/fs::u8path(name);
    const auto base=fs::canonical(nativeFilePath(directory));
    const auto parent=fs::canonical(nativeFilePath(path.parent_path()));
    const auto relative=parent.lexically_relative(base);
    if (relative.empty() || *relative.begin()=="..")
        throw std::invalid_argument("Expected a skin inside the scene directory");
    return readStoryBytes(path,4*1024*1024);
}

Bytes readTable(const EditorContext& context, const std::string& reference) {
    return readStoryBytes(mounted(context,reference),lua_data::dataBudget);
}

Json parse(const std::string& dataset) {
    if (dataset.size() > lua_data::dataBudget) throw std::invalid_argument("Story exceeds the dataset byte budget");
    auto remaining = lua_data::dataValues;
    return lua_data::parseDataset(dataset, remaining);
}

std::string encode(Json document, bool formatted) {
    Json wrapper{{"schemaVersion", 1}};
    wrapper["value"] = std::move(document);
    return formatted ? wrapper.dump(2) + '\n' : wrapper.dump();
}

void verify(const EditorContext& context, const Files& expected) {
    if (!(resolve(context, expected.binding.asset) == expected.binding))
        throw std::invalid_argument("Story binding changed. Reload the project source.");
    if (!(read(expected.binding, &expected) == expected))
        throw std::invalid_argument("Story changed outside this edit. Restore the original bytes or reload the source.");
}
} // namespace azurerender::story::source

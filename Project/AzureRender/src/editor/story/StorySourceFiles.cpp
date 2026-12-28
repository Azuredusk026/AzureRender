#include "editor/story/StorySourceFiles.hpp"

#include "editor/EditorContext.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "foundation/NativeFilePath.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"
#include <fstream>
#include <stdexcept>
#include <utility>

namespace azurerender::story::source {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

Bytes readBytes(const fs::path& file, std::size_t limit, const Bytes& previous = {}) {
    const auto path = nativeFilePath(file);
    if (fs::is_symlink(path) || !fs::is_regular_file(path))
        throw std::invalid_argument("Expected a regular project file: " + file.filename().u8string());
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > limit)
        throw std::invalid_argument("Missing or oversized story asset: " + file.filename().u8string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(bytes.data(), size) || input.peek() != std::ifstream::traits_type::eof() || input.bad())
        throw std::invalid_argument("Story asset changed while reading: " + file.filename().u8string());
    if (previous && *previous == bytes) return previous;
    return std::make_shared<const std::string>(std::move(bytes));
}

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
    return binding == other.binding && same(table, other.table) && same(layers, other.layers);
}

Binding resolve(const EditorContext& context) {
    Binding result;
    if (!context.isProject()) return result;
    for (const auto& node : context.scene().nodes) {
        if (result.layers.empty()) {
            const auto ui = context.componentData(node.id, "azure.game-ui");
            if (ui.is_object() && ui.value("enabled", true) && !ui.value("asset", "").empty()) {
                const auto path = mounted(context, ui.at("asset").get<std::string>());
                if (path.extension() == ".azure2d") result.layers = path;
            }
        }
        if (!result.table.empty()) continue;
        const auto script = context.componentData(node.id, "azure.script");
        if (!script.is_object() || !script.value("enabled", true)) continue;
        const auto manifest = script.value("librarySet", "");
        if (manifest.empty()) continue;
        const auto path = mounted(context, manifest);
        if (path.extension() != kLuaLibrarySetExtension) throw std::invalid_argument("Invalid library set extension");
        const auto set = parseLuaLibrarySet(Json::parse(*readBytes(path, 1024 * 1024)));
        for (const auto& table : set.tables) {
            if (table.name != "story") continue;
            result.reference = table.asset;
            result.table = mounted(context, table.asset);
            if (result.table.extension() != kLuaDataExtension) throw std::invalid_argument("Invalid story extension");
            break;
        }
    }
    if (!result.table.empty() && result.layers.empty())
        throw std::invalid_argument("Story editing requires a layered 2D scene");
    return result;
}

Files read(Binding binding, const Files* previous) {
    Files result{std::move(binding)};
    if (previous && !(previous->binding == result.binding)) previous = nullptr;
    if (!result.binding.table.empty())
        result.table = readBytes(result.binding.table, lua_data::dataBudget, previous ? previous->table : nullptr);
    if (!result.binding.layers.empty())
        result.layers = readBytes(result.binding.layers, 8 * 1024 * 1024, previous ? previous->layers : nullptr);
    return result;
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
    if (!(resolve(context) == expected.binding))
        throw std::invalid_argument("Story binding changed. Reload the project source.");
    if (!(read(expected.binding, &expected) == expected))
        throw std::invalid_argument("Story changed outside this edit. Restore the original bytes or reload the source.");
}

void replace(const EditorContext& context, const Files& expected, const std::string& next) {
    if (!expected.table) throw std::invalid_argument("A story table is required");
    // Shared engine datasets may be previewed. Only create a sibling temporary
    // file after resolving the destination through a project-owned mount.
    const auto& reference = expected.binding.reference;
    const auto mount = reference.substr(0, reference.find(":/"));
    if (!context.isProject() || mount == "engine" || !context.project().mounts.count(mount) ||
        context.project().resolve(reference) != expected.binding.table)
        throw std::invalid_argument("Story writes require a writable project mount");
    const auto target = nativeFilePath(expected.binding.table);
    const auto pending = target.parent_path() / (".story-" + newDocumentIdentity() + ".tmp");
    try {
        std::ofstream file(pending, std::ios::binary | std::ios::trunc);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.write(next.data(), static_cast<std::streamsize>(next.size()));
        file.close();
        verify(context, expected);
        fs::rename(pending, target);
    } catch (...) {
        std::error_code ignored;
        fs::remove(pending, ignored);
        throw;
    }
}
} // namespace azurerender::story::source

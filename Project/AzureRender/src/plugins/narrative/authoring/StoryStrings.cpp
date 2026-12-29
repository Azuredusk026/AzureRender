#include "plugins/narrative/authoring/StoryStrings.hpp"

#include "editor/EditorContext.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "foundation/NativeFilePath.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender::story {
namespace fs = std::filesystem;
using Json = nlohmann::json;

// Keys refer to authored identifiers. Two equal lines can have different
// translations. An explicit choice id survives insertion and reordering.
Json stringTable(const Json& document) {
    auto strings = Json::object();
    auto copy = [&](const std::string& key, const Json& value, const char* field) {
        if (value.contains(field)) strings[key] = value.at(field);
    };
    for (const auto& line : document.at("nodes")) {
        const auto id = line.at("id").get<std::string>();
        copy("line/"+id,line,"text");
        copy("speaker/"+id,line,"speaker");
        if (line.contains("choices")) {
            unsigned index = 0;
            for (const auto& c : line.at("choices")) {
                const auto key = c.value("id",std::to_string(++index));
                copy("choice/"+id+"/"+key,c,"text");
            }
        }
    }
    if (document.contains("player")) {
        const auto& player = document.at("player");
        copy("title",player,"title");
        copy("subtitle",player,"subtitle");
    }
    if (document.contains("cast"))
        for (const auto& [id,actor] : document.at("cast").items()) copy("cast/"+id,actor,"name");
    if (document.contains("chapters"))
        for (const auto& chapter : document.at("chapters")) {
            copy("chapter/"+chapter.at("id").get<std::string>(),chapter,"title");
            for (const auto& scene : chapter.at("scenes"))
                copy("scene/"+scene.at("id").get<std::string>(),scene,"title");
        }
    if (document.contains("hotspots"))
        for (const auto& area : document.at("hotspots"))
            copy("hotspot/"+area.at("id").get<std::string>(),area,"label");
    if (document.contains("gallery"))
        for (const auto& item : document.at("gallery"))
            copy("gallery/"+item.at("id").get<std::string>(),item,"title");
    const auto dictionary = [&](const Json& data, const char* name, const std::string& prefix) {
        if (data.contains(name))
            for (const auto& [id,value] : data.at(name).items()) strings[prefix+id] = value;
    };
    dictionary(document,"messages","message/");
    const auto locale = document.value("localization",Json::object());
    dictionary(locale,"labels","ui/");
    dictionary(locale,"phrases","phrase/");
    return Json{{"schemaVersion",1},{"value",{{"story",document.at("id")},{"revision",document.at("revision")},
        {"locale",locale.value("source","und")},{"strings",std::move(strings)}}}};
}

namespace {
struct Capacity {
    std::size_t bytes = lua_data::dataBudget;
    std::size_t values = lua_data::dataValues;
    lua_data::ModuleBudget modules;

    Json root(const std::string& data) {
        if (data.size() > bytes) throw std::invalid_argument("No space for another Lua root. Split the story first.");
        bytes -= data.size();
        return lua_data::parseDataset(data, values);
    }
};

struct Translation {
    std::string table;
    Json text = Json::object();
    Json review = Json::object();
};

// Charge all retained data. A replacement can use the allowance of its
// previous version. Loading the old table separately also rejects shadowed keys.
Translation selectLanguage(const EditorContext& context, const Json& story, const std::string& locale,
                           const source::Files& files, const Json& manifest, Capacity& space) {
    Translation result;
    if (!locale.empty()) {
        if (story.contains("localization")) {
            const auto& config = story.at("localization");
            for (const auto& language : config.at("languages"))
                if (language.at("id") == locale && locale != config.at("source"))
                    result.table = language.at("table").get<std::string>();
        }
        if (result.table.empty() || result.table == "story")
            throw std::invalid_argument("Select an existing target language or export source strings.");
    }
    if (!files.table || source::assemble(files, &space.modules) != story)
        throw std::invalid_argument("The story has changed on disk. Reload the source before exporting.");
    space.root(*files.table);
    for (const auto& table : parseLuaLibrarySet(manifest).tables) {
        if (table.name == "story") continue;
        const bool selected = table.name == result.table;
        Capacity old;
        auto& budget = selected ? old : space;
        auto data = budget.root(*source::readTable(context, table.asset));
        for (const auto& file : table.modules)
            lua_data::mergeModule(data, budget.modules.decode(*source::readTable(context, file)));
        if (!selected) continue;
        if (data.at("story") != story.at("id") || data.at("locale") != locale || !data.at("strings").is_object())
            throw std::invalid_argument("The selected translation belongs to a different story or language.");
        result.review["previousRevision"] = data.value("revision", Json(nullptr));
        result.text = std::move(data.at("strings"));
    }
    if (!locale.empty() && result.review.empty()) throw std::invalid_argument("Missing translation table for "+locale);
    return result;
}

void refresh(Json& table, Translation& previous, const std::string& locale) {
    auto& strings = table.at("strings");
    auto& review = previous.review;
    review["source"] = table;
    review["missing"] = Json::array();
    table["locale"] = locale;
    for (auto& [key, text] : strings.items()) {
        const auto it = previous.text.find(key);
        if (it == previous.text.end()) {
            review["missing"].push_back(key);
            continue;
        }
        if (!it->is_string() || it->get_ref<const std::string&>().size() > 65536)
            throw std::invalid_argument("Invalid translation for "+key);
        text = std::move(*it);
        previous.text.erase(it);
    }
    review["unmatched"] = std::move(previous.text);
}

using Parts = std::vector<std::pair<std::string, std::string>>;

// Split only at key boundaries, counting UTF-8 bytes after JSON escaping.
// No author-supplied identifier becomes a native filename.
void encodePart(const std::string& name, Json group, Parts& parts) {
    if (group.empty()) return;
    auto data = source::encode({{"strings", group}}, true);
    if (data.size() <= lua_data::dataBudget && group.size()+4 <= lua_data::dataValues) {
        parts.emplace_back(name+kLuaDataExtension, std::move(data));
        return;
    }
    if (group.size() == 1) throw std::invalid_argument("One translation exceeds the Lua module limit");
    Json left = Json::object(), right = Json::object();
    for (auto& [key, text] : group.items())
        (left.size() < group.size()/2 ? left : right)[key] = std::move(text);
    encodePart(name+"-1", std::move(left), parts);
    encodePart(name+"-2", std::move(right), parts);
}

Parts byChapter(const Json& story, Json& strings) {
    std::map<std::string, std::size_t> chapters, scenes, lines;
    std::vector<Json> groups(1, Json::object());
    if (story.contains("chapters")) {
        for (const auto& chapter : story.at("chapters")) {
            const auto i = groups.size();
            groups.push_back(Json::object());
            chapters[chapter.at("id").get<std::string>()] = i;
            for (const auto& scene : chapter.at("scenes")) {
                scenes[scene.at("id").get<std::string>()] = i;
                for (const auto& line : scene.at("nodes")) lines[line.get<std::string>()] = i;
            }
        }
    }
    for (auto& [key, text] : strings.items()) {
        const auto slash = key.find('/');
        const auto type = key.substr(0, slash);
        std::size_t index = 0;
        if (slash != std::string::npos) {
            const auto id = key.substr(slash+1, key.find('/',slash+1)-slash-1);
            if (type=="chapter") index = chapters.at(id);
            else if (type=="scene") index = scenes.at(id);
            else if (type=="line" || type=="speaker" || type=="choice") index = lines[id];
        }
        groups[index][key] = std::move(text);
    }
    strings.clear();
    Parts parts;
    for (std::size_t i=0; i<groups.size(); ++i)
        encodePart(i ? "chapter-"+std::to_string(i) : "common", std::move(groups[i]), parts);
    return parts;
}

// Only the final publish step makes the handoff visible to the author.
// Clean up files we wrote, leaving any unrelated contents intact.
class Staging {
    fs::path path_;
    std::vector<fs::path> written_;
public:
    explicit Staging(const fs::path& parent) : path_(nativeFilePath(parent/(".locale-"+newDocumentIdentity()))) {
        if (!fs::create_directory(path_)) throw std::runtime_error("Cannot reserve translation staging directory");
    }
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;
    ~Staging() {
        if (path_.empty()) return;
        std::error_code ignored;
        for (const auto& f : written_) fs::remove(f, ignored);
        fs::remove(path_, ignored);
    }
    void write(const std::string& file, const std::string& data) {
        written_.push_back(path_/file);
        std::ofstream stream(written_.back(), std::ios::binary);
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.write(data.data(), static_cast<std::streamsize>(data.size()));
        stream.close();
    }
    void publish(const fs::path& target, bool folder) {
        const auto file = nativeFilePath(target);
        if (fs::exists(fs::symlink_status(file))) throw std::runtime_error("Translation export path is occupied");
        if (folder) {
            fs::rename(path_, file);
            path_.clear();
        } else {
            std::error_code error;
            fs::create_hard_link(written_.front(), file, error);
            if (error) fs::copy_file(written_.front(), file, fs::copy_options::none);
        }
    }
};

void checkDescriptor(Json manifest, const Json& descriptor, bool replace) {
    if (replace) {
        for (auto& table : manifest.at("tables"))
            if (table.at("name") == descriptor.at("name")) table = descriptor;
    } else {
        manifest.at("tables").push_back(descriptor);
    }
    parseLuaLibrarySet(manifest);
    if (manifest.dump(2).size()+1 > 1024*1024)
        throw std::invalid_argument("Translated library set would exceed one MiB");
}
} // namespace

Json exportStrings(const EditorContext& context, const Json& document, bool split, const std::string& locale) {
    if (!context.isProject() || context.project().file.empty())
        throw std::invalid_argument("Save a project before exporting strings");
    const auto files = source::read(source::resolve(context));
    if (!files.manifest) throw std::invalid_argument("Missing story library set");
    const auto manifest = Json::parse(*files.manifest);
    Capacity space;
    auto previous = selectLanguage(context, document, locale, files, manifest, space);
    auto envelope = stringTable(document);
    auto table = std::move(envelope.at("value"));
    const auto count = table.at("strings").size();
    if (!locale.empty()) refresh(table, previous, locale);
    Parts parts;
    std::string data;
    if (!split && locale.empty()) data = source::encode(table, true);
    // Seven values account for the envelope and the four header fields.
    if (data.empty() || data.size()>space.bytes || count+7>space.values) {
        parts = byChapter(document, table.at("strings"));
        data = source::encode(std::move(table), true);
    }
    auto candidate = space.root(data);
    for (const auto& part : parts)
        lua_data::mergeModule(candidate, space.modules.decode(part.second));
    if (candidate.at("strings").size()!=count) throw std::logic_error("Incomplete translation export");

    const auto root = fs::canonical(context.project().file.parent_path());
    const auto dir = root/"Translations";
    if (fs::is_symlink(dir)) throw std::invalid_argument("Linked translation directory");
    fs::create_directories(dir);
    if (fs::canonical(dir).parent_path()!=root) throw std::invalid_argument("Translation directory outside project");
    const auto& ref = files.binding.reference;
    const auto parent = ref.substr(0,ref.find_last_of('/')+1);
    const bool folder = !parts.empty() || !locale.empty();
    for (int i=1; i<=9999; ++i) {
        const auto name = "strings-"+std::to_string(i);
        const auto leaf = dir/name;
        const auto file = dir/(name+kLuaDataExtension);
        if (fs::exists(fs::symlink_status(file)) || fs::exists(fs::symlink_status(leaf))) continue;
        const auto prefix = parent + name;
        const auto target = folder ? leaf/"strings.azluadata" : file;
        const auto tableName = locale.empty() ? "locale_"+std::to_string(i) : previous.table;
        if (locale.empty() && std::any_of(manifest.at("tables").begin(),manifest.at("tables").end(),
            [&](const Json& t) { return t.at("name")==tableName; })) continue;
        const auto proposed = files.binding.table.parent_path() / (folder ? leaf : file).filename();
        if (fs::exists(fs::symlink_status(proposed))) continue;
        Json descriptor = {{"name",tableName},{"asset",prefix+(folder?"/strings.azluadata":kLuaDataExtension)}};
        for (const auto& part : parts) descriptor["modules"].push_back(prefix+"/"+part.first);
        checkDescriptor(manifest, descriptor, !locale.empty());
        Json result = {{"path",target.generic_u8string()},{"count",count},{"table",descriptor},
                       {"modules",parts.size()},{"locale",candidate.at("locale")}};
        Staging stage(dir);
        stage.write("strings.azluadata", data);
        if (folder) {
            for (const auto& part : parts) stage.write(part.first, part.second);
            stage.write("table.json", descriptor.dump(2)+"\n");
            if (!locale.empty()) {
                result["missing"] = previous.review.at("missing").size();
                result["unmatched"] = previous.review.at("unmatched").size();
                stage.write("review.json", previous.review.dump(2)+"\n");
            }
        }
        source::verify(context, files);
        stage.publish(folder ? leaf : file, folder);
        return result;
    }
    throw std::runtime_error("Translation export directory is full");
}
} // namespace azurerender::story

#include "plugins/narrative/authoring/StoryDiagnostics.hpp"
#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "plugins/narrative/authoring/StoryStrings.hpp"
#include "assets/Scene2D.hpp"
#include "editor/EditorContext.hpp"
#include "foundation/NativeFilePath.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <filesystem>
#include <stdexcept>
#include <utility>

namespace azurerender::story::diagnostics {
namespace {
void translations(Report& report, const Json& story, const Json& keys, const Json& locale,
                  const std::string& id, const std::string& file, const std::map<std::string,std::string>& files) {
    if (locale.value("story","")!=story.at("id") || locale.value("locale","")!=id ||
        !locale.contains("strings") || !locale.at("strings").is_object()) {
        report.add("error","invalid-locale","","localization","Incompatible language table for "+id,file);
        return;
    }
    const auto& strings=locale.at("strings");
    for (const auto& [key,value] : keys.items()) {
        const auto slash=key.find('/');
        const auto kind=key.substr(0,slash);
        const bool dialogue=kind=="line" || kind=="choice";
        const auto node=(dialogue || kind=="speaker") ?
            key.substr(slash+1,key.find('/',slash+1)-slash-1) : std::string{};
        const auto found=files.find(key);
        const auto& location=found==files.end() ? file : found->second;
        if (!strings.contains(key)) {
            report.add("warning","missing-string",node,key,id+" uses the source text.",file);
        } else if (!strings.at(key).is_string() || strings.at(key).get_ref<const std::string&>().size()>65536) {
            report.add("error","invalid-string",node,key,"Expected language text up to 65536 bytes.",location);
        } else if (dialogue) {
            report.caption(strings.at(key).get_ref<const std::string&>(), node, key, location,
                           value.get_ptr<const std::string*>());
        } else if (key=="phrase/confirm" && value.is_string()) {
            const auto hasSlot=[](const Json& line) {
                return line.get_ref<const std::string&>().find("{slot}")!=std::string::npos;
            };
            if (hasSlot(value)!=hasSlot(strings.at(key)))
                report.add("warning","translation-fields",node,key,"Review save confirmation token {slot}.",location);
        }
    }
    for (const auto& [key,value] : strings.items()) {
        if (!keys.contains(key)) {
            const auto owner=files.find(key);
            report.add("note","orphan-string","",key,"No matching source text.",owner==files.end()?file:owner->second);
        }
    }
}

void tables(Report& report, const EditorContext& context, const source::Files& files,
            const LuaLibrarySet& manifest, const Json& story, lua_data::ModuleBudget& budget) {
    std::map<std::string,std::string> languages;
    Json keys;
    if (story.contains("localization")) {
        const auto& config=story.at("localization");
        keys=stringTable(story).at("value").at("strings");
        for (const auto& language : config.at("languages")) {
            if (language.at("id")==config.at("source")) continue;
            const auto name=language.at("table").get<std::string>();
            if (name=="story" || !languages.emplace(name,language.at("id").get<std::string>()).second)
                report.add("error","invalid-locale","","localization","Expected a distinct translation table: "+name);
        }
    }
    auto bytes=lua_data::dataBudget-files.table->size();
    auto remaining=lua_data::dataValues;
    // Charge the same shared root-table allowance as the runtime, before
    // appending any modules. No script is evaluated as part of inspection.
    lua_data::parseDataset(*files.table,remaining);
    for (const auto& table : manifest.tables) {
        if (table.name=="story") continue;
        const auto found=languages.find(table.name);
        auto location=table.asset;
        try {
            const auto data=source::readTable(context,table.asset);
            if (data->size()>bytes) throw std::invalid_argument("Lua root table byte budget exceeded.");
            bytes-=data->size();
            auto value=lua_data::parseDataset(*data,remaining);
            std::map<std::string,std::string> locations;
            for (const auto& reference : table.modules) {
                location=reference;
                auto module=budget.decode(*source::readTable(context,reference));
                if (found!=languages.end() && module.contains("strings"))
                    for (const auto& [key,text] : module.at("strings").items()) locations[key]=reference;
                lua_data::mergeModule(value,std::move(module));
            }
            if (found!=languages.end())
                translations(report,story,keys,value,found->second,table.asset,locations);
        } catch (const std::exception& error) {
            report.add("error","invalid-table","",table.name,error.what(),location);
        }
        if (found!=languages.end()) languages.erase(found);
    }
    for (const auto& [name,id] : languages)
        report.add("error","missing-table","","localization","No table '"+name+"' for "+id,files.binding.manifest.reference);
}
} // namespace

void languageTables(Report& report, const EditorContext& context, const source::Files& files,
                    const Json& story, lua_data::ModuleBudget& budget) {
    const auto manifest=parseLuaLibrarySet(Json::parse(*files.manifest));
    tables(report,context,files,manifest,story,budget);
}

void resources(Report& report, const EditorContext& context, const source::Files& files,
               const Json& story, lua_data::ModuleBudget& budget) {
    namespace fs=std::filesystem;
    std::map<std::string,bool> assets;
    const auto asset=[&](const std::string& name, const std::string& node, const std::string& field) {
        auto [cached,first]=assets.emplace(name,false);
        if (first) {
            try { context.assets().resolveReference(name); cached->second=true; }
            catch (const std::exception&) { /* Emit a diagnostic for each reference. */ }
        }
        if (!cached->second) report.add("error","missing-asset",node,field,"Missing resource '"+name+"'.");
    };
    std::map<std::string,std::string> sources;
    for (const auto& entity : context.scene().nodes) {
        const auto data=context.componentData(entity.id,"azure.audio-source");
        if (data.is_object() && data.value("enabled",true)) sources[entity.id]=data.value("asset","");
    }
    const auto media=[&](const Json& row, const std::string& node, const std::string& field) {
        if (row.contains("asset")) asset(row.at("asset").get<std::string>(),node,field+".asset");
        if (!row.contains("entity")) return;
        const auto name=row.at("entity").get<std::string>();
        const auto it=sources.find(name);
        if (it==sources.end()) report.add("error","missing-audio",node,field+".entity","No active audio source '"+name+"'.");
        else asset(it->second,node,field+".entity");
    };
    for (const auto& row : story.at("nodes")) {
        const auto id=row.at("id").get<std::string>();
        if (row.contains("movie")) media(row.at("movie"),id,"movie");
        if (!row.contains("audio")) continue;
        std::size_t i=0;
        for (const auto& cue : row.at("audio")) media(cue,id,"audio["+std::to_string(i++)+"]");
    }
    if (story.contains("player")) {
        const auto& player=story.at("player");
        for (const auto* key : {"blip","trailer"})
            if (player.contains(key)) media(player.at(key),"",std::string("player.")+key);
    }
    if (story.contains("gallery"))
        for (const auto& item : story.at("gallery")) media(item,"","gallery."+item.value("id",""));
    if (story.contains("links"))
        for (const auto& [id,link] : story.at("links").items())
            for (const auto* key : {"level","returnLevel"}) asset(link.at(key).get<std::string>(),"","links."+id+"."+key);

    if (files.layers) {
        const auto scene=Scene2D::parse(Json::parse(*files.layers));
        const auto parent=files.binding.layers.parent_path();
        for (const auto& name : scene.dependencies()) {
            std::error_code error;
            if (!fs::is_regular_file(nativeFilePath(parent/fs::u8path(name)),error))
                report.add("error","missing-asset","","scene","Missing 2D resource '"+name+"'.",files.binding.layers.filename().u8string());
        }
        if (scene.layers() && !scene.layers()->ui.empty() && story.contains("skin"))
            skin(report,context,files,story,scene.layers()->ui);
    } else if (!files.binding.view.empty()) {
        std::error_code error;
        if (!fs::is_regular_file(nativeFilePath(files.binding.view),error))
            report.add("error","missing-asset","","ui","Missing overlay document.");
    }
    if (!files.manifest) return;
    const auto manifest=parseLuaLibrarySet(Json::parse(*files.manifest));
    for (const auto& library : manifest.libraries) asset(library,"","libraries");
    tables(report,context,files,manifest,story,budget);
}
} // namespace azurerender::story::diagnostics

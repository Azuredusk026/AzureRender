#include "plugins/narrative/authoring/StoryDiagnostics.hpp"
#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/stages/LayeredStory.hpp"
#include "plugins/narrative/AuthoringBindings.hpp"
#include "assets/Scene2D.hpp"
#include "narrative/CommandValidation.hpp"
#include "narrative/NarrativeFlow.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "runtime/LuaDataset.hpp"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace azurerender::story {
namespace diagnostics {
namespace {
constexpr std::size_t rowLimit=4096;
constexpr std::size_t referencePage=16;
std::string bounded(const std::string& value) {
    if (value.size()<=1024) return value;
    std::size_t end=1021;
    while (end && (value[end]&0xc0)==0x80) --end;
    return value.substr(0,end)+"...";
}
}

void Report::add(const char* severity, const char* code, const std::string& node,
                 const std::string& field, const std::string& message, const std::string& file) {
    const std::string_view type=severity;
    auto& count=type=="error" ? errors : (type=="warning" ? warnings : notes);
    // Keep a per-severity allowance, so a large set of warnings cannot hide errors.
    if (++count>rowLimit) return;
    const auto found=locations.find(node);
    const auto& location=!file.empty() ? file : (found!=locations.end() ? found->second : root);
    issues.push_back({{"severity",severity},{"code",code},{"node",bounded(node)},{"field",bounded(field)},
                      {"message",bounded(message)},{"file",bounded(location)}});
}

void Report::inspect(const Json& story, const source::Files& files) {
    root=files.binding.reference;
    for (std::size_t i=0; i<files.modules.size(); ++i) {
        const auto& module=files.binding.modules[i];
        for (const auto& scene : story.at("chapters").at(i).at("scenes"))
            for (const auto& id : scene.at("nodes")) locations[id.get<std::string>()]=module.reference;
    }
    rich=story.contains("player") && story.at("player").value("richText",false);
    if (story.contains("variables")) {
        for (const auto& [name,value] : story.at("variables").items()) {
            if (!value.is_primitive()) add("error","invalid-default","","variables."+name,"Expected a scalar.");
            else defaults.emplace(name,value.is_string() ? value.get<std::string>() : value.dump());
        }
    }
    if (files.gameplay) gameplayReferences(*this,files);
    const auto row=[&](const Json& data,const std::string& id,const std::string& prefix,const std::string& file) {
        if (data.contains("when")) for (const auto& [name,value] : data.at("when").items())
            variable(name,id,prefix+"when."+name,true,false,file);
        if (data.contains("set")) for (const auto& [name,value] : data.at("set").items())
            variable(name,id,prefix+"set."+name,value.is_object(),true,file);
        if (data.contains("text")) caption(data.at("text").get_ref<const std::string&>(),id,prefix+"text",file);
    };
    for (const auto& line : story.at("nodes")) {
        const auto& id=line.at("id").get_ref<const std::string&>();
        row(line,id,{},{});
        if (!line.contains("choices")) continue;
        std::size_t i=0;
        for (const auto& choice : line.at("choices")) row(choice,id,"choices["+std::to_string(i++)+"].",{});
    }
    // Hotspots live in the root even when their source belongs to a chapter.
    if (story.contains("hotspots")) for (const auto& area : story.at("hotspots"))
        row(area,area.value("source",""),"hotspots."+area.value("id","")+".",root);
}

void Report::variable(const std::string& name, const std::string& node, const std::string& field,
                      bool read, bool write, const std::string& file) {
    if (!defaults.count(name)) {
        add("error","uninitialized",node,field,"Declare a default for '"+name+"' before use.",file);
        return;
    }
    if (read) reads.insert(name);
    if (write) writes.insert(name);
    if (!usage.contains(name)) return;
    auto& info=usage.at(name);
    const auto n=info.at("total").get<std::size_t>();
    info["total"]=n+1;
    if (read) info["reads"]=info.at("reads").get<std::size_t>()+1;
    if (write) info["writes"]=info.at("writes").get<std::size_t>()+1;
    if (n<offset || n-offset>=referencePage) return;
    const auto it=locations.find(node);
    const auto& location=!file.empty() ? file : it==locations.end() ? root : it->second;
    info.at("sites").push_back({{"file",location},{"node",node},{"field",field},{"read",read},{"write",write}});
}

void Report::caption(const std::string& text, const std::string& node, const std::string& field,
                     const std::string& file, const std::string* original) {
    if (!rich) return;
    std::vector<std::string> names;
    try { UiCaption parsed(text,defaults,&names); }
    catch (const std::exception& error) { add("error","caption",node,field,error.what(),file); return; }
    // A repeated placeholder is one edit location, independent of its
    // occurrence count or of word order in the localized line.
    const std::set<std::string> actual(names.begin(),names.end());
    for (const auto& name : actual) variable(name,node,field,true,false,file);
    if (!original || (names.empty() && original->find('{')==std::string::npos)) return;

    // Compare semantic references, not the order or spelling of markup.
    // Translation may reorder fields or repeat the same word for clarity.
    std::vector<std::string> sourceNames;
    try { UiCaption source(*original,defaults,&sourceNames); }
    catch (const std::invalid_argument&) { return; } // Already diagnosed in the original script.
    const std::set<std::string> expected(sourceNames.begin(), sourceNames.end());
    if (expected==actual) return;
    std::string detail;
    for (const auto& name : expected) {
        if (!defaults.count(name)) return;
        if (!actual.count(name)) detail += " missing {"+name+"}";
    }
    for (const auto& name : actual) {
        if (!defaults.count(name)) return;
        if (!expected.count(name)) detail += " added {"+name+"}";
    }
    add("warning","translation-fields",node,field,"Review translation variables:"+detail,file);
}

Json Report::result() {
    const auto rank=[](const Json& row) {
        const auto& severity=row.at("severity");
        return severity=="error" ? 0 : (severity=="warning" ? 1 : 2);
    };
    std::stable_sort(issues.begin(),issues.end(),[&](const Json& a,const Json& b){return rank(a)<rank(b);});
    if (issues.size()>rowLimit) issues.erase(issues.begin()+rowLimit,issues.end());
    Json result={{"nodes",nodes},{"reachable",reachable},{"errors",errors},{"warnings",warnings},
                 {"notes",notes},{"omitted",errors+warnings+notes-issues.size()}};
    result["issues"]=std::move(issues);
    return result;
}
} // namespace diagnostics

nlohmann::json variableReferences(const EditorContext& context, const nlohmann::json& document,
                                  const std::string& name, std::size_t offset, const std::string& asset) {
    using Json=nlohmann::json;
    if (name.empty() && offset) throw std::invalid_argument("Select a variable before paging its references.");
    const auto files=source::read(source::resolve(context,asset));
    lua_data::ModuleBudget budget;
    if (asset.empty() && source::assemble(files,&budget)!=document)
        throw std::invalid_argument("Story changed on disk. Refresh it before inspecting variables.");
    diagnostics::Report report;
    report.offset=offset;
    report.usage=Json::object();
    if (document.contains("variables")) for (const auto& item : document.at("variables").items()) {
        if (!name.empty() && name!=item.key()) continue;
        report.usage[item.key()]={{"reads",0},{"writes",0},{"total",0},{"sites",Json::array()}};
    }
    if (!name.empty() && !report.usage.contains(name)) throw std::invalid_argument("Unknown variable: "+name);
    report.inspect(document,files);
    if (document.contains("localization")) diagnostics::languageTables(report,context,files,document,budget);
    Json result={{"offset",offset},{"pageSize",diagnostics::referencePage},{"complete",report.errors==0}};
    if (report.errors) result["error"]=report.result().at("issues").front();
    result["variables"]=std::move(report.usage);
    return result;
}

nlohmann::json checkSources(const EditorContext& context, const narrative::AuthoringBindings& catalogBindings,
                            const std::string& asset, const nlohmann::json* working) {
    using Json=nlohmann::json;
    diagnostics::Report report;
    try {
        auto binding=source::resolve(context,asset);
        report.root=binding.reference;
        if (binding.table.empty()) throw std::invalid_argument("No story binding in this level.");
        const auto files=source::read(std::move(binding));
        lua_data::ModuleBudget budget;
        auto story=working ? *working : source::assemble(files,&budget);
        report.inspect(story,files);
        diagnostics::flow(report,story);
        diagnostics::resources(report,context,files,story,budget);
        if (story.contains("variables")) {
            for (const auto& [name,value] : story.at("variables").items()) {
                if (report.reads.count(name)) continue;
                if (report.writes.count(name))
                    report.add("note","write-only","","variables."+name,"No local read of '"+name+"'.");
                else report.add("warning","unused","","variables."+name,"Unused variable '"+name+"'.");
            }
        }
        // Also apply the normal loader's structural checks. Never publish this copy.
        const auto scene = files.layers ? Scene2D::parse(Json::parse(*files.layers)).layers() : nullptr;
        auto catalog=source::commandCatalog(files);
        if (!catalog) catalog=std::make_shared<const narrative::NarrativeCommandRegistry>();
        const auto issues=narrative::inspectCommands(story,*catalog);
        for (const auto& item : issues)
            report.add("error","command",item.node,item.field,item.message);
        if (issues.empty()) {
            const auto stage=!asset.empty() ? StoryStage{programProjection} :
                             files.stage ? catalogBindings.stages.readers().projection(source::parse(*files.stage),story,scene)
                                         : layeredStory(scene);
            StoryDocument validated(std::move(story),stage,std::move(catalog));
            if (!asset.empty() || files.stage) {
                for (const auto& issue : narrative::inspectAutomaticFlow(*validated.projection().program()))
                    report.add("error","automatic-flow",issue.node,issue.field,issue.message);
            }
            if (files.stage) {
                const auto& program=*validated.projection().program();
                auto view=catalogBindings.stages.create(context,source::parse(*files.stage),scene);
                narrative::validateStage(program,view->adapter());
                try {
                    catalogBindings.checkGameplay(context,files,program);
                } catch (const std::exception& error) {
                    report.add("error","gameplay","","narrativeGameplay",error.what(),files.binding.gameplay.reference);
                }
            }
        }
    } catch (const std::exception& error) {
        report.add("error","source","","",error.what());
    }
    return report.result();
}
} // namespace azurerender::story

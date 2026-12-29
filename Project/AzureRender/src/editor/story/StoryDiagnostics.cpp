#include "editor/story/StoryDiagnostics.hpp"
#include "editor/story/StorySourceFiles.hpp"
#include "editor/story/StoryDocument.hpp"
#include "assets/Scene2D.hpp"
#include "runtime/LuaDataset.hpp"

#include <algorithm>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace azurerender::story {
namespace diagnostics {
namespace {
constexpr std::size_t rowLimit=4096;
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

void Report::variable(const std::string& name, const std::string& node, const std::string& field,
                      bool read, bool write, const std::string& file) {
    if (!defaults.count(name)) {
        add("error","uninitialized",node,field,"Declare a default for '"+name+"' before use.",file);
        return;
    }
    if (read) reads.insert(name);
    if (write) writes.insert(name);
}

void Report::caption(const std::string& text, const std::string& node, const std::string& field,
                     const std::string& file, const std::string* original) {
    if (!rich) return;
    std::vector<std::string> names;
    try { UiCaption parsed(text,defaults,&names); }
    catch (const std::exception& error) { add("error","caption",node,field,error.what(),file); return; }
    for (const auto& name : names) variable(name,node,field,true,false,file);
    if (!original || (names.empty() && original->find('{')==std::string::npos)) return;

    // Compare semantic references, not the order or spelling of markup.
    // Translation may reorder fields or repeat the same word for clarity.
    std::vector<std::string> sourceNames;
    try { UiCaption source(*original,defaults,&sourceNames); }
    catch (const std::invalid_argument&) { return; } // Already diagnosed in the original script.
    const std::set<std::string> expected(sourceNames.begin(), sourceNames.end()), actual(names.begin(), names.end());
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

nlohmann::json checkSources(const EditorContext& context) {
    using Json=nlohmann::json;
    diagnostics::Report report;
    try {
        auto binding=source::resolve(context);
        report.root=binding.reference;
        if (binding.table.empty()) throw std::invalid_argument("No story binding in this level.");
        const auto files=source::read(std::move(binding));
        lua_data::ModuleBudget budget;
        auto story=source::assemble(files,&budget);
        for (std::size_t i=0; i<files.modules.size(); ++i) {
            const auto& module=files.binding.modules[i];
            for (const auto& scene : story.at("chapters").at(i).at("scenes"))
                for (const auto& id : scene.at("nodes")) report.locations[id.get<std::string>()]=module.reference;
        }
        report.rich=story.contains("player") && story.at("player").value("richText",false);
        if (story.contains("variables")) {
            for (const auto& [name,value] : story.at("variables").items()) {
                if (!value.is_primitive()) report.add("error","invalid-default","","variables."+name,"Expected a scalar.");
                else report.defaults.emplace(name,value.is_string() ? value.get<std::string>() : value.dump());
            }
        }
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
        const auto scene=Scene2D::parse(Json::parse(*files.layers)).layers();
        if (!scene) throw std::invalid_argument("Expected a layered 2D scene.");
        StoryDocument validated(std::move(story),*scene);
    } catch (const std::exception& error) {
        report.add("error","source","","",error.what());
    }
    return report.result();
}
} // namespace azurerender::story

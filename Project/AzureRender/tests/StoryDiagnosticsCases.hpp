#pragma once
#include "plugins/narrative/NarrativePlugin.hpp"
#include "editor/EditorContext.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace azurerender::diagnostics_test {
inline void storyGraph(const std::filesystem::path& project) {
    using Json=nlohmann::json;
    const auto file=project.parent_path()/"assets"/"story.azluadata";
    std::ifstream stream(file,std::ios::binary);
    const std::string original(std::istreambuf_iterator<char>(stream),{});
    stream.close();
    auto context=EditorContext::openProject(project);
    EditorSession session(context, narrative::catalog());
    if (!session.edit("story.describe")) throw std::runtime_error("Missing installed story");
    const auto check=[&] {
        const auto result=session.edit("story.check");
        if (!result) throw std::runtime_error("Story check failed: "+session.lastError());
        return result.value;
    };
    const auto has=[](const Json& report,const char* code,const char* node) {
        const auto& rows=report.at("issues");
        return std::any_of(rows.begin(),rows.end(),[&](const auto& row) {
            return row.at("code")==code && row.at("node")==node;
        });
    };
    const auto clean=check();
    if (clean.at("errors")!=0 || clean.at("reachable")!=3 || has(clean,"unreachable","signal"))
        throw std::runtime_error("Valid forward edge or hotspot rejected: "+clean.dump());
    const auto skin=file.parent_path()/"dialog.rml";
    std::ifstream markup(skin,std::ios::binary);
    const std::string rml(std::istreambuf_iterator<char>(markup),{});
    markup.close();
    auto draft=rml;
    draft.insert(draft.find("</body>"),R"(
        <!-- <button data-action="ignored"/> -->
        <div id="probe" data-action="pause" data-action-on-release="restart"
             data-action-on-blur="player-exit" data-action-on-escape="ui-region:probe"/>
        <button id="probe" data-action="bad-click" data-action-on-release="bad-release"
                data-action-on-blur="bad-blur" data-action-on-escape="bad-escape"/>)");
    std::ofstream(skin,std::ios::binary | std::ios::trunc)<<draft;
    const auto invalid=check();
    if (invalid.at("errors")!=5 || !has(invalid,"duplicate-element",""))
        throw std::runtime_error("RML action checks missed conflicting bindings: "+invalid.dump());
    for (const auto* command : {"bad-click","bad-release","bad-blur","bad-escape"}) {
        bool found=false;
        for (const auto& issue : invalid.at("issues"))
            found|=issue.at("code")=="missing-action" && issue.at("file")=="dialog.rml" &&
                    issue.at("field").get<std::string>().find("#probe.data-action")==0 &&
                    issue.at("message").get<std::string>().find(command)!=std::string::npos;
        if (!found) throw std::runtime_error("Unregistered RML action was not located");
    }
    std::ofstream(skin,std::ios::binary | std::ios::trunc)<<"<rml><body>";
    if (!has(check(),"skin-parse","")) throw std::runtime_error("Invalid skin scanned as plain text");
    std::ofstream(skin,std::ios::binary | std::ios::trunc)<<"<rml><body/></rml>";
    if (!has(check(),"missing-element","")) throw std::runtime_error("Missing skin root not detected");
    std::ofstream(skin,std::ios::binary | std::ios::trunc)<<rml;
    if (check()!=clean) throw std::runtime_error("Restored skin produced stale diagnostics");
    auto input=Json::parse(original);
    auto& story=input["value"];
    story["variables"]["unused"]=true;
    story["variables"]["fixed"]=false;
    story["nodes"][0]["choices"]=Json::array({
        {{"text","Never"},{"when",{{"fixed",true}}},{"next","orphan"}},
        {{"text","Take it"},{"next","quiet"}}});
    auto& second=story["nodes"][1];
    second.erase("next");
    second["set"]={{"typo",{{"op","+="},{"value",1}}}};
    second["audio"]=Json::array({{{"entity","broken-voice"},{"channel","voice"},{"volume",1.0}}});
    story["nodes"].push_back({{"id","orphan"},{"next","cycle"},{"text","Missed"}});
    story["nodes"].push_back({{"id","cycle"},{"next","orphan"},{"text","Back"}});
    story["gallery"][0]["asset"]="assets:/missing-cover.png";
    story["hotspots"][1].erase("when");
    std::ofstream(file,std::ios::binary | std::ios::trunc)<<input.dump();
    const auto dirty=check();
    if (!has(dirty,"unreachable","orphan") || !has(dirty,"unreachable","cycle") ||
        !has(dirty,"dead-end","quiet") || !has(dirty,"unused","") || !has(dirty,"uninitialized","quiet") ||
        !has(dirty,"missing-audio","quiet") || !has(dirty,"missing-asset","") || has(dirty,"unreachable","signal"))
        throw std::runtime_error("Incomplete story analysis: "+dirty.dump());
    if (session.edit("story.describe").value.at("document").at("nodes").size()!=3)
        throw std::runtime_error("Checking invalid disk bytes published an invalid graph");
    story["nodes"][1]={{"id","quiet"},{"text","{not_set} {{literal}"},{"ending",true}};
    story["player"]={{"title","Station"},{"richText",true}};
    story["nodes"][0]["choices"][0].erase("when");
    story["nodes"][0]["choices"][1]["next"]="missing";
    story["hotspots"][0]["node"]="quiet";
    std::ofstream(file,std::ios::binary | std::ios::trunc)<<input.dump();
    const auto changed=check();
    if (has(changed,"dead-end","quiet") || !has(changed,"uninitialized","quiet") ||
        !has(changed,"missing-target","pan") || has(changed,"unreachable","cycle"))
        throw std::runtime_error("Ending, placeholder or invalid edge analysis failed: "+changed.dump());
    // Both paths meet at quiet with different values. A stopped walk or
    // last-writer-wins propagation would hide one of the two continuations.
    input=Json::parse(original);
    auto& merged=input["value"];
    merged.erase("hotspots");
    auto& nodes=merged["nodes"];
    nodes[0]["choices"]=Json::array({
        {{"text","Yes"},{"next","quiet"},{"set",{{"clues",{{"op","+="},{"value",2}}}}}},
        {{"text","No"},{"next","quiet"}}});
    nodes[1].erase("next");
    nodes[1]["choices"]=Json::array({
        {{"text","Yes"},{"next","signal"},{"when",{{"clues",{{"op",">="},{"value",2}}}}}},
        {{"text","No"},{"next","pan"},{"when",{{"clues",0}}}}});
    nodes[2].erase("choices");
    nodes[2]["ending"]=true;
    std::ofstream(file,std::ios::binary | std::ios::trunc)<<input.dump();
    const auto joined=check();
    if (joined.at("errors")!=0 || joined.at("reachable")!=3 || has(joined,"blocked-choice","quiet"))
        throw std::runtime_error("Path join dropped a branch: "+joined.dump());
    nodes[0]["choices"].erase(0);
    std::ofstream(file,std::ios::binary | std::ios::trunc)<<input.dump();
    const auto fixed=check();
    if (fixed.at("reachable")!=2 || !has(fixed,"blocked-choice","quiet") || !has(fixed,"unreachable","signal"))
        throw std::runtime_error("Constant branch survived: "+fixed.dump());
    std::ofstream(file,std::ios::binary | std::ios::trunc)<<original;
    auto patch=[&](const char* field,const Json& value) {
        return bool(session.edit("story.node.patch",{{"node","quiet"},{"field",field},{"value",value}}));
    };
    if (patch("ending",true) || !patch("next","") || !has(check(),"dead-end","quiet") ||
        !patch("ending",true) || has(check(),"dead-end","quiet") || patch("next","pan") ||
        !session.edit("history.undo") || !has(check(),"dead-end","quiet") ||
        !session.edit("history.undo") || has(check(),"dead-end","quiet"))
        throw std::runtime_error("Explicit ending broke routing or source history");
}
} // namespace azurerender::diagnostics_test

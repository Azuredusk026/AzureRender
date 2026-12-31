#pragma once
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/authoring/StoryStrings.hpp"
#include <stdexcept>

namespace azurerender::choice_test {
// Exercise the registered operation on a split project with legacy, ordinal
// translation keys. The caller also verifies the four source files bytewise.
inline void editBranch(EditorSession& session) {
    using Json=nlohmann::json;
    const auto check=[](bool ok,const char* reason){if (!ok) throw std::runtime_error(reason);};
    auto& source=narrative::source(session);
    const auto imported=source.document();
    check(bool(session.edit("story.node.insert",{{"id","branch-end"},{"after","quiet"},{"text","End"},
                                                {"preset","dusk"},{"duration",1.0}})),
          "Could not create an acyclic target in the split fixture");
    const auto original=source.document();
    const auto rows=[&] {return source.document().at("nodes").at(0).at("choices");};
    const auto initial=rows();
    const auto edit=[&](Json params) {
        params["node"]="pan";
        return bool(session.edit("story.choice.edit",std::move(params)));
    };
    const auto undo=[&] {return bool(session.edit("history.undo"));};
    const auto redo=[&] {return bool(session.edit("history.redo"));};
    const Json value={{"text","Last call"},{"next","branch-end"},
                      {"when",{{"lit",false},{"clues",{{"op",">="},{"value",1}}}}},
                      {"set",{{"lit",true},{"clues",{{"op","-="},{"value",1}}}}}};
    const Json update={{"action","set"},{"index",0},{"expected",initial[0]},{"value",value}};
    auto loop=update;
    loop["value"]["next"]="quiet";
    check(!edit(loop) && rows()==initial,"A choice followed an existing return path back to itself");
    check(edit(update),"Atomic choice edit was rejected");
    const auto changed=rows();
    check(changed[0]==value && changed[1]==initial[1],"Choice fields did not change together");
    check(!edit(update),"A stale copy replaced the current choice");
    for (const Json& invalid : {Json{{"next","lost"}},Json{{"link","unknown"}},Json{{"id","different"}},
                               Json{{"when",{{"lit",{{"op",">"},{"value",true}}}}}},
                               Json{{"set",{{"clues","wrong type"}}}},Json{{"text",""}}}) {
        Json req=update;
        req["expected"]=changed[0];
        req["value"].update(invalid);
        check(!edit(req) && rows()==changed,"Rejected choice edit changed the document");
    }
    check(undo() && source.document()==original && redo() && rows()==changed && undo(),
          "A single choice edit must use a single undo step");
    const auto keys=story::stringTable(original);
    Json move={{"action","move"},{"index",1},{"to",0},{"expected",initial[1]},{"destination",initial[0]}};
    check(edit(move),"Reordering a legacy choice failed");
    auto reordered=rows();
    check(reordered[0].at("id")=="2" && reordered[1].at("id")=="1" &&
          story::stringTable(source.document())==keys,"Moving a choice reassigned an ordinal translation");
    check(!edit(move),"Reordering with stale input was accepted");
    auto next=move;
    next["expected"]=reordered[1];
    check(!edit(next),"An outdated destination was accepted");
    next["destination"]=reordered[0];
    next["to"]=2;
    check(!edit(next) && undo() && source.document()==original,"Reordering over the end changed history");

    check(edit({{"action","move"},{"index",0},{"to",1},{"expected",initial[0]},{"destination",initial[1]}}) &&
          rows()==reordered && undo(),"Later destination used an insertion index instead of a final index");
    check(edit({{"action","remove"},{"index",0},{"expected",initial[0]}}) &&
          rows().size()==1 && rows()[0].at("id")=="2" && undo() && rows()==initial,
          "A surviving legacy choice lost its translation key");
    Json append={{"action","add"},{"index",2},{"value",value}};
    check(edit(append) && !edit(append),"Append accepted an outdated list size");
    const auto added=rows()[2];
    const Json remove={{"action","remove"},{"index",2},{"expected",added}};
    check(edit(remove) && rows()==initial && !edit(remove),"Removing a branch touched other rows");
    check(edit(append) && rows()[2].at("id")!=added.at("id"),
          "An appended choice inherited the deleted choice's translation");
    auto old=update;
    old["index"]=2;
    old["expected"]=rows()[2];
    old["value"]["text"]="Edited, keeping the same key";
    check(edit(old) && rows()[2].at("id")==old["expected"].at("id"),"Replace changed a translation key");
    check(undo() && undo() && undo() && undo() && source.document()==original,
          "Undo did not restore the original choice list");
    check(undo() && source.document()==imported,"The temporary target changed the imported story");
}
} // namespace azurerender::choice_test

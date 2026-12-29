#pragma once
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include <stdexcept>
#include <string>

namespace azurerender::variable_test {
// The station fixture is split before this runs. Node references live in
// chapters, while the two triggers belong to the root table.
inline void editCatalog(EditorSession& session) {
    using Json = nlohmann::json;
    const auto check=[](bool ok,const char* msg) { if (!ok) throw std::runtime_error(msg); };
    auto& source=narrative::source(session);
    const auto original=source.document();
    const auto refs=[&](Json args=Json::object()) {
        const auto result=session.edit("story.variable.references",args);
        check(bool(result),"Could not index story variables");
        return result.value.at("variables");
    };
    const auto index=refs();
    const auto& clues=index.at("clues");
    check(clues.at("total")==4 && clues.at("reads")==4 && clues.at("writes")==2 &&
          clues.at("sites")[0].at("file")=="assets:/story.azluadata" &&
          clues.at("sites")[0].at("node")=="pan","Wrong read/write counts or hotspot owner");
    check(index.at("lit").at("sites")[0].at("file")=="assets:/story.station.azluadata",
          "Branch references lost their chapter");
    const auto tail=refs({{"id","clues"},{"offset",3}});
    check(tail.size()==1 && tail.at("clues").at("sites").size()==1 &&
          tail.at("clues").at("sites")[0]==clues.at("sites")[3],"Reference page drifted");
    check(!session.edit("story.variable.references",{{"id","unknown"}}) &&
          !session.edit("story.variable.references",{{"offset",1}}),"Invalid reference query was accepted");
    const auto add=[&](const std::string& id,Json value) {
        return bool(session.edit("variable-set",{{"id",id},{"create",true},{"value",value}}));
    };
    const auto undo=[&] {return bool(session.edit("history.undo"));};
    const auto redo=[&] {return bool(session.edit("history.redo"));};
    check(!add("clues",4) && !add("wrong name",1) && !add("bad",Json::array()) &&
          source.document()==original,"Invalid variable declaration changed the script");
    check(add("count",3.5) && add("beacon",true) && add("coast","north"),"A typed declaration failed");
    check(source.document().at("revision")==original.at("revision").get<int>()+3,"Wrong save revision");
    check(!session.edit("variable-set",{{"id","count"},{"expected",1},{"value",7}}) &&
          !session.edit("variable-set",{{"id","count"},{"expected",3.5},{"value",false}}) &&
          !session.edit("variable-set",{{"id","absent"},{"expected",0},{"value",3}}) &&
          !session.edit("variable-remove",{{"id","count"},{"expected",1}}),
          "A stale or mistyped update succeeded");
    check(bool(session.edit("variable-set",{{"id","count"},{"expected",3.5},{"value",7}})),
          "Integer and decimal values should share one numeric type");
    const Json empty=Json::object();
    const Json next={{"count",{{"op","-="},{"value",2}}},{"coast","west"},{"beacon",false}};
    const auto assign=[&](Json before,Json after) {
        return bool(session.edit("story.node.assign",{{"node","pan"},{"expected",before},{"value",after}}));
    };
    check(assign(empty,next) && !assign(empty,{{"count",0}}) && !assign(next,{{"count","oops"}}),
          "A node assignment overwrote a newer or incompatible value");
    const auto assigned=source.document();
    const auto counts=refs();
    check(counts.at("beacon").at("writes")==1 && counts.at("beacon").at("reads")==0 &&
          counts.at("count").at("reads")==1 && counts.at("count").at("writes")==1 &&
          counts.at("count").at("sites")[0].at("field")=="set.count","Incorrect assignment operators");
    check(!session.edit("variable-remove",{{"id","coast"},{"expected","north"}}) &&
          source.document()==assigned && undo() && redo() && source.document()==assigned,
          "A referenced variable was removed or a rejected edit entered history");
    check(assign(next,empty) && !source.document().at("nodes")[0].contains("set") &&
          session.edit("variable-remove",{{"id","count"},{"expected",7}}) &&
          !source.document().at("variables").contains("count"),"Clearing assignments did not release their references");
    for (int i=0;i<7;++i) check(undo(),"Failed to undo one variable transaction");
    check(source.document()==original,"A read-only query or a rejected update changed the undo stack");
}
} // namespace azurerender::variable_test

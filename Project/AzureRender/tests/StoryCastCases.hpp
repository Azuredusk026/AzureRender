#pragma once
#include "editor/EditorContext.hpp"
#include "editor/EditorSession.hpp"
#include "editor/story/StorySourceSession.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace azurerender::cast_test {
inline void contracts(const std::filesystem::path& project) {
    using Json = nlohmann::json;
    const auto check=[](bool ok,const char* msg) { if (!ok) throw std::runtime_error(msg); };
    const auto read=[](const auto& path) {
        std::ifstream input(path,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),{});
    };
    const auto assets=project.parent_path()/"assets";
    const auto scene=assets/"platform.azure2d", root=assets/"story.azluadata";
    const auto initial=read(scene), bytes=read(root);
    auto expanded=Json::parse(initial);
    for (auto item : Json::parse(initial).at("items").get<Json::array_t>()) {
        if (item.at("id")!="coat" && item.at("id")!="face") continue;
        item["id"]=item.at("id").get<std::string>()+"2";
        expanded["items"].push_back(item);
    }
    const auto fixture=expanded.dump(2)+"\n";
    std::ofstream(scene,std::ios::binary)<<fixture;
    {
        auto context=EditorContext::openProject(project);
        EditorSession session(context);
        auto& source=session.storySource();
        const auto original=source.document();
        const auto& guide=original.at("cast").at("guide");
        const auto plan=session.edit("story.cast.plan",{{"source","guide"}});
        check(bool(plan),"Cannot plan independent cast layers");
        const auto& result=plan.value;
        check(result.at("canCopy") && result.at("requirements").at(1).at("variants")==3 &&
              !session.edit("story.cast.plan",{{"source","absent"}}),"Incorrect cast requirements");
        const auto listed=[&](const char* layer) {
            for (const auto& slot : result.at("available")) if (slot.at("id")==layer) return true;
            return false;
        };
        check(listed("coat2") && listed("face2") && !listed("coat") && !listed("face") &&
              !listed("platform") && !listed("beacon"),"Reserved layer offered as a sprite");
        const Json mapping={{"coat","coat2"},{"face","face2"}};
        const Json copy={{"source","guide"},{"id","other"},{"name","Uma"},{"expected",guide},{"mapping",mapping}};
        auto wrong=copy;
        wrong["expected"]["color"]="changed";
        check(!session.edit("story.cast.copy",wrong),"Stale source accepted");
        for (const auto& invalid : {Json{{"coat","coat2"}},Json{{"coat","coat2"},{"face","face"}},
                                    Json{{"coat","face2"},{"face","face2"}},Json{{"coat","face2"},{"face","coat2"}},
                                    Json{{"coat","platform"},{"face","face2"}},Json{{"coat","coat2"},{"face","face2"},{"x","x"}}}) {
            wrong=copy; wrong["mapping"]=invalid;
            check(!session.edit("story.cast.copy",wrong),"Invalid layer mapping succeeded");
        }
        check(read(root)==bytes && source.document()==original && session.edit("story.cast.copy",copy),
              "Cannot create an independent actor");
        const auto copied=source.document();
        const auto& other=copied.at("cast").at("other");
        check(copied.at("cast").at("guide")==guide && other.at("name")=="Uma" &&
              other.at("layers")==Json::array({"coat2","face2"}) &&
              other.at("expressions").at("smile")==Json{{"face2",3}} &&
              other.at("blink")==guide.at("blink") && other.at("mouth")==guide.at("mouth") &&
              !session.edit("story.cast.copy",copy) &&
              !session.edit("story.cast.plan",{{"source","guide"}}).value.at("canCopy").get<bool>(),
              "Actor expressions or layer ownership changed");
        const auto& before=original.at("nodes").at(2);
        const Json replace={{"node","signal"},{"action","replace"},{"id","other"},{"from","guide"},
                            {"expected",before.at("actors")}};
        check(session.edit("story.cast.stage",replace) && !session.edit("story.cast.stage",replace),
              "Replacement failed or repeated a stale command");
        const auto staged=source.document();
        const auto& after=staged.at("nodes").at(2);
        auto poses=before.at("actors"); poses[0]["actor"]="other";
        auto timeline=before.at("timeline");
        for (const auto* channel : {"pose","expression"})
            for (auto& key : timeline[channel]) key["actor"]="other";
        check(after.at("actors")==poses && after.at("timeline")==timeline && after.at("speakerActor")=="other",
              "Replacement lost the speaker, pose or timeline");
        Json add={{"node","signal"},{"action","add"},{"id","guide"},{"expression","idle"},
                  {"offset",{-130,12}},{"expected",poses}};
        check(session.edit("story.cast.stage",add) && !session.edit("story.cast.stage",add),
              "Could not place a second actor exactly once");
        auto duo=source.document().at("nodes").at(2).at("actors");
        check(duo.size()==2 && duo[1].at("offset")==add.at("offset"),"Second actor placement drift");
        Json remove={{"node","signal"},{"action","remove"},{"id","other"},{"expected",duo}};
        check(!session.edit("story.cast.stage",remove),"Removal orphaned actor keyframes");
        remove["id"]="guide";
        check(session.edit("story.cast.stage",remove) &&
              source.document().at("nodes").at(2)==after,"Removal changed the other actor");
        const auto final=source.document();
        for (int i=0;i<4;++i) check(bool(session.edit("history.undo")),"Cannot undo a cast edit");
        check(source.document()==original && read(root)==bytes,"Undo did not restore original story");
        for (int i=0;i<4;++i) check(bool(session.edit("history.redo")),"Cannot redo a cast edit");
        check(source.document()==final,"Redo changed the staged cast");
        for (int i=0;i<4;++i) check(bool(session.edit("history.undo")),"Cannot clean up a cast edit");
    }
    check(read(root)==bytes && read(scene)==fixture,"A cast edit rewrote the scene or left a dirty story");
    std::ofstream(scene,std::ios::binary)<<initial;
}
} // namespace azurerender::cast_test

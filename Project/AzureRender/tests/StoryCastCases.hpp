#pragma once
#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorContext.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "assets/Layered2DBindings.hpp"
#include "plugins/narrative/authoring/StoryCast.hpp"
#include "editor/EditorSession.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <chrono>
#include <thread>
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
        EditorSession session(context, narrative::catalog());
        auto& source=narrative::source(session);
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
#ifdef _WIN32
        // An open CRT reader admits shared reads but not atomic replacement.
        // A persistent reader must leave the revision and bytes unchanged.
        const auto locked=read(root);
        std::ifstream reader(root,std::ios::binary);
        check(reader.is_open(),"Open sharing fixture");
        check(!session.edit("story.cast.stage",replace) && source.document()==copied && read(root)==locked,
              "A blocked publication changed the document");
        auto release=std::async(std::launch::async,[hold=std::move(reader)]() mutable {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            hold.close();
        });
#endif
        check(session.edit("story.cast.stage",replace) && !session.edit("story.cast.stage",replace),
              "Replacement failed or repeated a stale command");
#ifdef _WIN32
        release.get();
#endif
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

    // No spare layers on the original art. Clone only bound sprites, with
    // a scene + story checkpoint that can be retried after a file conflict.
    auto context=EditorContext::openProject(project);
    EditorSession session(context, narrative::catalog());
    auto& source=narrative::source(session);
    auto& preview=narrative::sequence(session);
    const auto original=source.document();
    const auto previous=source.bindView(scene);
    preview.seek({"signal",.79});
    auto full=*previous;
    const auto plan=[&]{ return story::castPlan(original,full,"guide"); };
    check(plan().at("canInstance") && plan().at("extraBindings")==5,"Wrong descriptor count");
    while (full.items.size()<layeredItemLimit-2) {
        auto extra=full.items.front();
        extra.id="filler-"+std::to_string(full.items.size());
        full.items.push_back(std::move(extra));
    }
    check(plan().at("canInstance").get<bool>(),"Last pair of item slots was unusable");
    full.items.push_back(full.items.back());
    full.items.back().id="one-too-many";
    check(!plan().at("canInstance").get<bool>(),"Item limit ignored");
    full.items.pop_back();
    for (auto& item : full.items) {
        if (item.id.find("filler-")!=0) continue;
        const auto remaining=layeredBindingLimit-5-layeredBindingCount(full);
        item.variants.resize((std::min)(remaining,std::size_t{32}),item.image);
        if (layeredBindingCount(full)==layeredBindingLimit-5) break;
    }
    check(plan().at("canInstance").get<bool>(),"Last five bindings were unusable");
    full.items.back().variants.push_back(full.items.back().image);
    check(!plan().at("canInstance").get<bool>(),"Descriptor limit ignored");
    const Json request={{"source","guide"},{"expected",original.at("cast").at("guide")},
                        {"id","rider"},{"name","Uma"},{"tint","#a2bdff"}};
    auto invalid=request;
    invalid["tint"]="#xyz";
    check(!session.edit("story.cast.instance",invalid),"Invalid tint was accepted");
    invalid=request; invalid["expected"]["name"]="stale";
    check(!session.edit("story.cast.instance",invalid),"Instance created from a stale actor");
    invalid=request; invalid["id"]="guide";
    check(!session.edit("story.cast.instance",invalid) && !context->canUndo(),"Duplicate instance entered history");
    const auto result=session.edit("story.cast.instance",request);
    check(bool(result),"Cannot duplicate a cast actor on the original scene");
    const auto& mapping=result.value.at("mapping");
    const auto coat=mapping.at("coat"), face=mapping.at("face");
    const auto cloned=source.document();
    const auto& actor=cloned.at("cast").at("rider");
    const auto expandedBytes=read(scene), clonedBytes=read(root);
    const auto updated=Json::parse(expandedBytes);
    auto wanted=Json::parse(initial);
    const auto originalItems=wanted.at("items");
    for (auto item : originalItems) {
        const auto key=item.at("id").get<std::string>();
        if (!mapping.contains(key)) continue;
        item["id"]=mapping.at(key);
        item["color"]="#a2bdff";
        wanted["items"].push_back(item);
    }
    check(updated==wanted && coat!=face && actor.at("layers")==Json::array({coat,face}) &&
          actor.at("expressions").at("smile")==Json{{face.get<std::string>(),3}} &&
          cloned.at("revision")==original.at("revision").get<int>()+1 &&
          source.bindView(scene)!=previous && preview.scene()->items.size()==previous->items.size()+2 &&
          preview.cursor().id=="signal" && preview.cursor().seconds==.79,"Sprite duplication changed bindings or cursor");
    auto expectedRows=original.at("presets").at("gold");
    for (auto row : original.at("presets").at("gold")) {
        if (row[0]!="motion" && row[0]!="deform") continue;
        if (row[1]=="coat") row[1]=coat;
        else if (row[1]=="face") row[1]=face;
        else continue;
        expectedRows.push_back(row);
    }
    check(cloned.at("presets").at("gold")==expectedRows,"Clone lost authored motion");
    std::ofstream(scene,std::ios::binary)<<expandedBytes<<" ";
    check(!session.edit("history.undo") && read(root)==clonedBytes && read(scene)==expandedBytes+" " &&
          source.document()==cloned && context->canUndo(),"Undo overwrote an external scene edit");
    std::ofstream(scene,std::ios::binary)<<expandedBytes;
    check(session.edit("history.undo") && read(root)==bytes && read(scene)==initial &&
          preview.scene()==previous && preview.cursor().seconds==.79,"Undo did not restore both bound files");
    std::ofstream(root,std::ios::binary)<<bytes<<" ";
    check(!session.edit("history.redo") && read(root)==bytes+" " && read(scene)==initial &&
          context->canRedo(),"Redo overwrote an external script edit");
    std::ofstream(root,std::ios::binary)<<bytes;
    check(session.edit("history.redo") && read(root)==clonedBytes && read(scene)==expandedBytes &&
          source.document()==cloned && preview.scene()!=previous && preview.cursor().seconds==.79,
          "Redo did not restore actor and new sprite layers");
    check(session.edit("history.undo") && read(scene)==initial && read(root)==bytes,
          "Instance did not round trip");
}
} // namespace azurerender::cast_test

#pragma once
#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorContext.hpp"
#include "editor/EditorSession.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/authoring/StoryDocument.hpp"
#include "plugins/narrative/authoring/LayeredStory.hpp"
#include "assets/Scene2D.hpp"
#include "runtime/Layered2DCommands.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace azurerender::layout_test {
inline void contract(const std::filesystem::path& project) {
    using Json=nlohmann::json;
    const auto root=project.parent_path()/"assets";
    const auto scene=Scene2D::load(root/"platform.azure2d").layers();
    const auto bytes=[&] {
        std::ifstream file(root/"story.azluadata",std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    const auto saved=bytes();
    auto context=EditorContext::openProject(project);
    EditorSession session(context, narrative::catalog());
    const auto original=narrative::source(session).document();
    const auto edit=[&](const std::string& name,const Json& before,const Json& after) {
        return bool(session.edit("story.layout.edit",{{"role",name},{"expected",before},{"value",after}}));
    };
    const auto empty=Json::array();
    const Json panel={.05,.63,.90,.32};
    if (!edit("dialog",empty,panel)) throw std::runtime_error("Layout operation: "+session.lastError());
    const auto first=bytes();
    if (first==saved || narrative::source(session).document()["revision"]!=original["revision"])
        throw std::runtime_error("A style edit either did not persist or invalidated game saves");
    if (edit("dialog",empty,{0.,0.,1.,.4}) || edit("dialog",panel,{.6,.5,.5,.5}) ||
        edit("save",empty,{.1,.2,0.,.06}) || edit("load",empty,{.1,-.2,.05,.05}) ||
        edit("choices",empty,{"a",.2,.3,.2}) || edit("wrong",empty,panel) || bytes()!=first)
        throw std::runtime_error("Invalid or stale layout was published");
    const auto style=[&](const char* field, double before, double after) {
        return bool(session.edit("story.layout.style",{{"field",field},{"expected",before},{"value",after}}));
    };
    if (!style("fontScale",1,1.4) || !style("panelOpacity",1,.7))
        throw std::runtime_error("Style operation: "+session.lastError());
    const auto styled=bytes();
    const auto& bookStyle=narrative::source(session).document();
    if (bookStyle.at("revision")!=original.at("revision") ||
        bookStyle.at("skin").at("layout").at("boxes").at("dialog")!=panel ||
        style("fontScale",1,1.1) || style("panelOpacity",.7,1.1) ||
        style("fontScale",1.4,.24) || style("padding",1,1.2) || bytes()!=styled)
        throw std::runtime_error("Style write lost a rectangle, revision, or stale-write check");
    if (!style("panelOpacity",.7,1) || !style("fontScale",1.4,1) ||
        narrative::source(session).document()["skin"]["layout"].contains("fontScale") ||
        !session.edit("history.undo") || !session.edit("history.undo") || bytes()!=styled ||
        !session.edit("history.undo") || !session.edit("history.undo") || bytes()!=first)
        throw std::runtime_error("Style undo did not restore prior overrides");
    const Json actors={.1,.1,.25,.5};
    if (!edit("actors",empty,actors)) throw std::runtime_error("Cannot reframe the cast");
    const auto layout=bytes();
    const auto check=[&](const Json& book) {
        const auto stage=story::layeredStory(scene);
        story::StoryDocument reference(original,stage), adjusted(book,stage);
        const Json fx={{"kind","dissolve"},{"duration",1.}};
        auto sample=[&](const story::StoryDocument& doc,double time) {
            Layered2DState result;
            applyLayered2DCommands(*scene,result,doc.sampleFrom("signal",time,"pan",.8,fx));
            return result;
        };
        const auto plain=sample(reference,.4);
        const auto framed=sample(adjusted,.4);
        const auto near=[](float a,float b) { return std::abs(a-b)<.001F; };
        const auto pair=[&](const auto& a,const auto& b) {
            for (const auto* layer : {"coat","face"}) {
                const auto& old=a.poses.at(layer);
                const auto& now=b.poses.at(layer);
                // Reference box [.25,0,.5,1] maps around (320,180) to (144,126).
                if (!near(now.scale,old.scale*.5F) ||
                    !near(336+now.offset[0],144+(336+old.offset[0]-320)*.5F) ||
                    !near(152+now.offset[1],126+(152+old.offset[1]-180)*.5F) ||
                    now.opacity!=old.opacity || now.variant!=old.variant)
                    throw std::runtime_error("The cast, face or timeline moved independently");
            }
            if (a.camera!=b.camera || a.seconds!=b.seconds) throw std::runtime_error("Camera or clock drift");
        };
        if (!framed.transition || !plain.transition) throw std::runtime_error("Missing second plate");
        pair(plain,framed);
        pair(*plain.transition->outgoing,*framed.transition->outgoing);
        sample(adjusted,1.4);
        pair(plain,sample(adjusted,.4));
    };
    check(narrative::source(session).document());
    {
        auto other=EditorContext::openProject(project);
        EditorSession reopened(other, narrative::catalog());
        check(narrative::source(reopened).document());
    }
    if (!session.edit("history.undo") || bytes()!=first || !session.edit("history.redo") || bytes()!=layout ||
        !session.edit("history.undo") || !session.edit("history.undo") || bytes()!=saved)
        throw std::runtime_error("Undo or redo of a layout lost source bytes");
}
} // namespace azurerender::layout_test

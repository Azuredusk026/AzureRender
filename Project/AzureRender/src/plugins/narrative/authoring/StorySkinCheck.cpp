#include "plugins/narrative/authoring/StoryDiagnostics.hpp"
#include "plugins/narrative/authoring/StoryLayout.hpp"
#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "editor/EditorContext.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/InputActions.hpp"
#include <pugixml.hpp>

#include <exception>

namespace azurerender::story::diagnostics {
namespace {
bool hostAction(const std::string& action) {
    // Handled by the game UI host before the input map is consulted.
    return action=="pause" || action=="restart" || action=="player-exit" ||
           (action.size()>10 && action.compare(0,10,"ui-region:")==0);
}

class Controls final : public pugi::xml_tree_walker {
public:
    Controls(Report& report, const std::string& file, const EditorContext& context)
        : report_(report), file_(file) {
        actions_.configure(application::configuration(context.project()).at("input"));
    }

    bool for_each(pugi::xml_node& node) override {
        if (node.type()!=pugi::node_element) return true;
        const std::string id=node.attribute("id").value();
        const auto selector=id.empty() ? std::string(node.name()) : "#"+id;
        if (!id.empty() && !elements_.insert(id).second)
            report_.add("error","duplicate-element","",selector,"Use a distinct element ID.",file_);
        for (const auto* field : {"data-action","data-action-on-release","data-action-on-blur","data-action-on-escape"}) {
            const std::string action=node.attribute(field).value();
            if (action.empty() || hostAction(action) || actions_.hasAction(action)) continue;
            // Data model expressions get their value at runtime.
            if (action.find("{{")!=std::string::npos) continue;
            report_.add("error","missing-action","",selector+"."+field,
                        "Register '"+action+"' in runtime.input. Use [] for a UI-only action.",file_);
        }
        return true;
    }

    void requireId(const std::string& id, const std::string& field) {
        if (!elements_.count(id) && reported_.insert(id).second)
            report_.add("error","missing-element","",field,"No element with id '"+id+"' in this skin.",file_);
    }

private:
    Report& report_;
    const std::string& file_;
    InputActions actions_;
    std::set<std::string> elements_, reported_;
};
} // namespace

void skin(Report& report, const EditorContext& context, const source::Files& files,
          const Json& story, const std::string& name) {
    source::Bytes rml;
    try {
        rml=source::readSkin(files.binding.layers.parent_path(),name);
    } catch (const std::exception& error) {
        report.add("warning","skin-parse","","skin.ui",error.what(),name);
        return;
    }
    // This is a static, non-executing scan. RmlUi can also consume markup
    // outside XML syntax, so a failed scan is not a runtime rejection.
    pugi::xml_document document;
    const auto parsed=document.load_buffer(rml->data(),rml->size(),pugi::parse_default,pugi::encoding_utf8);
    if (!parsed) {
        report.add("warning","skin-parse","","skin.ui",
                   "Static RML check stopped at byte "+std::to_string(parsed.offset)+". "+parsed.description(),name);
        return;
    }
    Controls controls(report,name,context);
    document.traverse(controls);
    const auto& skinData=story.at("skin");
    controls.requireId(skinData.at("root").get<std::string>(),"skin.root");
    const StoryLayout layout(story);
    if (layout.panelOpacity!=1)
        controls.requireId(layout.targets[StoryLayout::Dialog],"skin.layout.panelOpacity");
    const auto* mapping=skinData.contains("layout") && skinData.at("layout").contains("targets")
        ? &skinData.at("layout").at("targets") : nullptr;
    for (unsigned i=0; i<StoryLayout::Count; ++i) {
        if (i==StoryLayout::Actors) continue;
        const auto* role=StoryLayout::roles[i].name;
        if (mapping && mapping->contains(role))
            controls.requireId(layout.targets[i],std::string("skin.layout.targets.")+role);
        else if (layout.authored[i])
            controls.requireId(layout.targets[i],std::string("skin.layout.boxes.")+role);
    }
    if (story.contains("localization") && story.at("localization").contains("labels"))
        for (const auto& item : story.at("localization").at("labels").items())
            controls.requireId(item.key(),"localization.labels."+item.key());
    if (story.contains("gallery") && story.contains("player")) {
        for (const auto& entry : story.at("gallery")) {
            if (!entry.contains("sequence")) continue;
            for (const auto* id : {"vn-scene-controls","vn-scene-prev","vn-scene-next","vn-scene-pause",
                                   "vn-scene-index","vn-scene-restart"})
                controls.requireId(id,"gallery."+entry.value("id","")+".sequence");
            break;
        }
    }
}
} // namespace azurerender::story::diagnostics

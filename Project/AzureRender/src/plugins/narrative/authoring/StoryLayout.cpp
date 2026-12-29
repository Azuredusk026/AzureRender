#include "plugins/narrative/authoring/StoryLayout.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;
using Layout=StoryLayout;

Layout::Role roleFor(const std::string& name) {
    for (unsigned i=0; i<Layout::Count; ++i)
        if (name==Layout::roles[i].name) return static_cast<Layout::Role>(i);
    throw std::invalid_argument("Unknown layout role: "+name);
}
Layout::Rect rectangle(const Json& value) {
    if (!value.is_array() || value.size()!=4 ||
        !std::all_of(value.begin(),value.end(),[](const Json& n){return n.is_number();}) ||
        !Layered2DFrame::valid(value.get<Layout::Rect>()))
        throw std::invalid_argument("Use a positive normalized rectangle inside the canvas");
    return value.get<Layout::Rect>();
}
}

StoryLayout::StoryLayout(const Json& document) {
    const auto& skin=document.at("skin");
    for (unsigned i=0; i<Count; ++i) {
        boxes[i]=roles[i].box;
        targets[i]=roles[i].element;
    }
    if (!skin.contains("layout")) return;
    const auto& layout=skin.at("layout");
    fontScale=layout.value("fontScale",1.);
    panelOpacity=layout.value("panelOpacity",1.);
    if (layout.contains("actorReference")) reference=boxes[Actors]=rectangle(layout.at("actorReference"));
    if (layout.contains("boxes")) {
        const auto& items=layout.at("boxes");
        if (!items.is_object()) throw std::invalid_argument("Expected a layout box map");
        for (const auto& [name,box] : items.items()) {
            const auto role=roleFor(name);
            boxes[role]=rectangle(box);
            authored[role]=true;
        }
    }
    if (layout.contains("targets")) {
        const auto& items=layout.at("targets");
        if (!items.is_object()) throw std::invalid_argument("Expected a UI target map");
        for (const auto& [name,id] : items.items()) {
            const auto role=roleFor(name);
            const auto key=id.get<std::string>();
            if (role==Actors || key.empty() || key.size()>64 ||
                key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
                throw std::invalid_argument("Invalid layout element ID");
            targets[role]=key;
        }
        const std::set<std::string> distinct(targets.begin(),targets.end());
        if (distinct.size()!=Count) throw std::invalid_argument("Duplicate layout element ID");
    }
}

Json StoryLayout::current(const Json& document, Role role) {
    const auto& skin=document.at("skin");
    const auto* name=roles.at(role).name;
    if (skin.contains("layout") && skin.at("layout").contains("boxes")) {
        const auto& boxes=skin.at("layout").at("boxes");
        if (boxes.contains(name)) return boxes.at(name);
    }
    return Json::array();
}

void StoryLayout::style(Json& document, const Json& parameters) {
    if (document.value("storyVersion",1)!=2) throw std::invalid_argument("Styling requires Story v2");
    const auto& name=parameters.at("field").get_ref<const std::string&>();
    if (name!="fontScale" && name!="panelOpacity") throw std::invalid_argument("Unknown style factor");
    auto& skin=document.at("skin");
    const auto before=skin.contains("layout") ? skin.at("layout").value(name,1.) : 1.;
    if (parameters.at("expected")!=before) throw std::invalid_argument("Style changed since this gesture began");
    const auto value=parameters.at("value").get<double>();
    if (value==1) {
        if (skin.contains("layout")) {
            auto& layout=skin.at("layout");
            layout.erase(name);
            if (layout.empty()) skin.erase("layout");
        }
    } else skin["layout"][name]=value;
    // StoryDocument validates the factor range with the rest of the candidate.
}

void StoryLayout::edit(Json& document, const Json& parameters) {
    if (document.value("storyVersion",1)!=2) throw std::invalid_argument("Layout editing requires Story v2");
    const auto role=roleFor(parameters.at("role").get<std::string>());
    const auto* key=roles.at(role).name;
    const auto before=current(document,role);
    if (before!=parameters.at("expected")) throw std::invalid_argument("Layout changed since this gesture began");
    auto& skin=document.at("skin");
    if (!parameters.contains("value")) {
        if (before.empty()) throw std::invalid_argument("No layout override for this role");
        auto& layout=skin.at("layout");
        layout.at("boxes").erase(key);
        if (layout.at("boxes").empty()) layout.erase("boxes");
        if (layout.empty()) skin.erase("layout");
    } else {
        const auto& value=parameters.at("value");
        rectangle(value);
        skin["layout"]["boxes"][key]=value;
    }
    // Presentation changes preserve the story revision used by saves.
}
} // namespace azurerender::story

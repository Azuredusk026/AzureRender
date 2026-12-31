#include "plugins/narrative/authoring/StoryChoices.hpp"
#include "StoryCommandEdits.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;

// Do not derive an identity from the list size. A removed key can still
// be present in a translation kit that the writer has not imported yet.
std::string newChoiceId() {
    std::string id="option-";
    std::random_device random;
    constexpr char digits[]="0123456789abcdef";
    for (int i=0; i<3; ++i) {
        const auto bits=random();
        for (int shift=0; shift<32; shift+=4) id.push_back(digits[(bits>>shift)&15u]);
    }
    return id;
}

void expect(const Json& rows,std::size_t index,const Json& request,const char* key) {
    if (index>=rows.size() || !request.contains(key) || request.at(key)!=rows[index])
        throw std::invalid_argument("Choice list changed. Reopen this branch before editing.");
}
} // namespace

void editChoice(const Json& document,Json& node,const Json& request) {
    const auto action=request.at("action").get<std::string>();
    const auto index=request.at("index").get<std::size_t>();
    const bool named=document.value("storyVersion",1)==2;
    if (!node.contains("choices")) node["choices"]=Json::array();
    auto& choices=node.at("choices");
    const auto count=choices.size();
    const bool append=action=="add", move=action=="move";
    if (!append && !move && action!="set" && action!="remove")
        throw std::invalid_argument("Unknown choice action");
    const bool update=action=="set";
    const bool existing=!append;
    if (request.contains("expected")!=existing || request.contains("value")!=(append || update) ||
        request.contains("to")!=move || request.contains("destination")!=move)
        throw std::invalid_argument("Unexpected or missing choice fields for "+action);
    if (append) {
        if (count!=index) throw std::invalid_argument("Choice list length changed");
        if (count>=document.value("choiceSlots",512u)) throw std::invalid_argument("Story choice slots are full");
        auto value=request.at("value");
        if (!value.is_object()) throw std::invalid_argument("Expected a choice object");
        checkNewRoute(document,node.at("id"),value);
        if (named && !value.contains("id")) value["id"]=newChoiceId();
        choices.push_back(std::move(value));
        return;
    }
    expect(choices,index,request,"expected");
    if (update) {
        auto value=request.at("value");
        const auto& original=choices[index];
        if (!value.is_object()) throw std::invalid_argument("Expected a choice object");
        if (original.value("next","")!=value.value("next","") || original.value("link","")!=value.value("link",""))
            checkNewRoute(document,node.at("id"),value);
        if (value.contains("id") && value.at("id")!=original.value("id",std::to_string(index+1)))
            throw std::invalid_argument("A choice edit cannot replace its translation key");
        if (original.contains("id")) value["id"]=original.at("id");
        choices[index]=std::move(value);
        return;
    }
    const auto to=move ? request.at("to").get<std::size_t>() : count-1;
    if (move) {
        expect(choices,to,request,"destination");
        if (to==index) throw std::invalid_argument("Choose a different destination");
    }
    // Freeze only the old ordinal keys whose rows will change position,
    // even if translations have only been exported and are not yet bound.
    const auto first=move ? std::min(index,to) : index+1;
    const auto last=std::max(index,to);
    if (named) for (auto i=first; i<=last; ++i)
        if (!choices[i].contains("id")) choices[i]["id"]=std::to_string(i+1);
    auto& rows=choices.get_ref<Json::array_t&>();
    if (!move) rows.erase(rows.begin()+index);
    else if (index<to) std::rotate(rows.begin()+index,rows.begin()+index+1,rows.begin()+to+1);
    else std::rotate(rows.begin()+to,rows.begin()+index,rows.begin()+index+1);
}
} // namespace azurerender::story

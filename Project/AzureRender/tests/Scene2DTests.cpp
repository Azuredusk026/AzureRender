#include "assets/Scene2D.hpp"
#include <cmath>
#include <limits>
#include <iostream>
using namespace azurerender;
static void layeredScene() {
    using Json = nlohmann::json;
    const auto data = Json::parse(R"({
        "schemaVersion":2,"size":[1366,768],"camera":[15,0],"ambient":[0.4,0.5,0.7],"temperature":4800,
        "ui":"text/ui.rml","rules":["wipes/curtain.png"],"effects":{"rain":0.6,"beams":0.4,"bokeh":0.35,"ripple":0.1,"aperture":8},
        "lights":[{"kind":"point","vector":[42,90,840],"color":[1,0.5,0.2],"range":1100},
                  {"kind":"directional","vector":[1,-1,0.2],"color":[0.3,0.4,1]}],
        "particles":[{"id":"front","kind":"rain","depth":0.8,"count":77,"color":"#1199aa00"},
                     {"id":"back","kind":"dust","depth":0.15,"seed":3},
                     {"id":"leaves","kind":"leaves","depth":0.15}],
        "items":[{"id":"actor","kind":"sprite","image":"base.png","variants":["blink.png"],
                  "normal":"normal.png","mask":"mask.png","depth":0.7,"rect":[45,50,360,580],"sway":4,"hair":7,"water":0,"phase":-0.1,"motionRate":1.2},
                 {"id":"sky","kind":"rectangle","color":"#80808080","rect":[0,0,1366,768]},
                 {"id":"glass","kind":"rectangle","depth":0.7,"rect":[0,0,120,300],"parallax":1.2}]
    })");
    const auto source = Scene2D::parse(data);
    const auto scene = Scene2D::parse(Json::parse(source.encode().dump())).layers();
    if (!scene || source.encode() != data || source.dependencies().size() != 6 || scene->rules.at(0) != "wipes/curtain.png" ||
        scene->items.at(0).id != "sky" || scene->items.at(1).id != "actor" || scene->items.at(2).id != "glass" ||
        scene->items[1].deform != std::array<float, 4>{7, 0, 1.2F, -.1F} || scene->particles.size() != 3 ||
        scene->particles[0].id != "back" || scene->particles[1].id != "leaves" ||
        scene->particles[2].id != "front" || scene->particles[2].tint[3] != 0 ||
        scene->items[1].parallax != .7F || scene->items[2].parallax != 1.2F ||
        std::abs(scene->items[0].tint[0] - .21586F) > .0001F || scene->lights[1].range != 0)
        throw std::runtime_error("Layered scene roundtrip, stable order, linear tint or dependencies failed");
    const auto reject = [&](const char* key, const Json& value) {
        auto bad = data;
        bad.at(Json::json_pointer(key)) = value;
        try { Scene2D::parse(bad); } catch (const std::exception&) { return; }
        throw std::runtime_error(std::string("Accepted invalid layered scene field: ") + key);
    };
    reject("/schemaVersion", 3);
    reject("/ui", "text/../hidden.rml");
    reject("/rules/0", "../elsewhere.png");
    reject("/rules", Json::array({"a.png", "a.png"}));
    reject("/items/0/normal", "https://example.invalid/a");
    reject("/items/0/variants/0", "C:/invalid.png");
    reject("/items/2/id", "actor");
    reject("/items/0/depth", 1.01);
    reject("/effects/rain", -1);
    reject("/items/0/hair", -1);
    reject("/items/0/phase", 1024);
    reject("/items/0/motionRate", 20);
    reject("/particles/0/kind", "spark");
    reject("/particles/0/count", 1.25);
    reject("/particles/0/count", 1025);
    reject("/particles/1/seed", -1);
    reject("/particles/0/id", "actor");
    reject("/particles/1/id", "leaves");
    reject("/particles/2/depth", 1.1);
    Json budget = Json::array();
    for (int i = 0; i < 5; ++i)
        budget.push_back({{"id", "p" + std::to_string(i)}, {"kind", "rain"}, {"count", 1024}});
    reject("/particles", budget);
    reject("/lights/0/range", 0);
    reject("/lights/1/vector", {0,0,0});
    reject("/temperature", std::numeric_limits<double>::infinity());
}
int main(){try{
    layeredScene();
    const auto source=nlohmann::json{{"schemaVersion",1},{"size",{640,360}},{"items",nlohmann::json::array({{{"id","player"},{"kind","sprite"},{"rect",{20,30,40,40}},{"color","#ff0000"},{"layer",1}},{{"id","label"},{"kind","text"},{"rect",{20,10,180,70}},{"text",u8"中文标签 & <test>"},{"layer",2}}})}};
    auto scene=Scene2D::parse(source);const auto rml=scene.toRml();
    if(rml.find("&amp;")==std::string::npos||rml.find("&lt;test&gt;")==std::string::npos||scene.encode()!=source)throw std::runtime_error("2D document must retain identity and escape Chinese label content");
    for(auto invalid:{[&]{auto d=source;d["items"][1]["id"]="player";return d;}(),[&]{auto d=source;d["items"][0]["rect"]={0,0,-1,2};return d;}(),[&]{auto d=source;d["items"][0]["image"]="https://example.invalid/image";return d;}()}){
        bool failed=false;try{Scene2D::parse(invalid);}catch(const std::exception&){failed=true;}if(!failed)throw std::runtime_error("Malformed 2D documents must be rejected");
    }
    std::cout<<"2D scene schema, Chinese labels and safe content passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

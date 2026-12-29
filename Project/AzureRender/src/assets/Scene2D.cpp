#include "assets/Scene2D.hpp"
#include "assets/Layered2DBindings.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>
namespace azurerender {
namespace {
std::string escape(const std::string& value){std::string out;for(char c:value){switch(c){case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '\"':out+="&quot;";break;case '\'':out+="&#39;";break;default:out+=c;}}return out;}
bool id(const std::string& value){return !value.empty()&&value.size()<=64&&value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;}
void number(const nlohmann::json& value,double minimum,double maximum){if(!value.is_number()||!std::isfinite(value.get<double>())||value.get<double>()<minimum||value.get<double>()>maximum)throw std::invalid_argument("Invalid 2D coordinate or size");}

using Json = nlohmann::json;

void fields(const Json& object, std::initializer_list<const char*> allowed) {
    if (!object.is_object()) throw std::invalid_argument("Expected a 2D object");
    for (const auto& entry : object.items())
        if (std::find(allowed.begin(), allowed.end(), entry.key()) == allowed.end())
            throw std::invalid_argument("Unknown layered 2D field: " + entry.key());
}

float scalar(const Json& object, const char* name, float fallback, float low = 0, float high = 1) {
    if (!object.contains(name)) return fallback;
    const auto& value = object.at(name);
    number(value, low, high);
    return value.get<float>();
}

template<std::size_t N>
std::array<float, N> tuple(const Json& value, float low, float high) {
    if (!value.is_array() || value.size() != N) throw std::invalid_argument("Invalid 2D vector size");
    for (const auto& n : value) number(n, low, high);
    return value.get<std::array<float, N>>();
}

std::string relativeFile(const Json& value) {
    const auto path = value.get<std::string>();
    if (path.empty() || path.size() > 1024 || path.front() == '/' || path.find("..") != std::string::npos ||
        path.find_first_of(":\\\"'<>|*?") != std::string::npos ||
        std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 32; }))
        throw std::invalid_argument("2D resources require local relative paths");
    return path;
}

std::array<float, 4> linearTint(const std::string& code) {
    if ((code.size() != 7 && code.size() != 9) || code.front() != '#' ||
        code.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        throw std::invalid_argument("2D tint must be #RRGGBB or #RRGGBBAA");
    std::array<float, 4> result{1, 1, 1, 1};
    for (std::size_t i = 0; i < code.size() / 2; ++i) {
        const float c = static_cast<float>(std::stoi(code.substr(1 + 2 * i, 2), nullptr, 16)) / 255.F;
        result[i] = i == 3 ? c : c <= .04045F ? c / 12.92F : std::pow((c + .055F) / 1.055F, 2.4F);
    }
    return result;
}

std::shared_ptr<const Layered2DScene> parseLayers(const Json& source) {
    fields(source, {"schemaVersion", "size", "ui", "camera", "ambient", "temperature", "effects", "lights", "items", "rules", "particles"});
    auto scene = std::make_shared<Layered2DScene>();
    scene->size = tuple<2>(source.at("size"), 1, 8192);
    if (source.contains("rules")) {
        const auto& rules = source.at("rules");
        if (!rules.is_array() || rules.size() > 16) throw std::invalid_argument("Expected up to 16 wipe textures");
        for (const auto& rule : rules) {
            const auto file = relativeFile(rule);
            if (std::find(scene->rules.begin(), scene->rules.end(), file) != scene->rules.end())
                throw std::invalid_argument("Duplicate wipe texture: " + file);
            scene->rules.push_back(file);
        }
    }
    if (source.contains("ui")) {
        scene->ui = relativeFile(source.at("ui"));
        if (std::filesystem::u8path(scene->ui).extension() != ".rml")
            throw std::invalid_argument("Layered UI requires an Rml document");
    }
    if (source.contains("camera")) scene->camera = tuple<2>(source.at("camera"), -100000, 100000);
    if (source.contains("ambient")) scene->ambient = tuple<3>(source.at("ambient"), 0, 8);
    scene->temperature = scalar(source, "temperature", 6500, 1500, 15000);
    if (source.contains("effects")) {
        const auto& fx = source.at("effects");
        fields(fx, {"focus", "aperture", "rain", "ripple", "beams", "bokeh", "origin"});
        scene->focus = scalar(fx, "focus", .5F);
        scene->aperture = scalar(fx, "aperture", 0, 0, 32);
        scene->rain = scalar(fx, "rain", 0);
        scene->ripple = scalar(fx, "ripple", 0);
        scene->beams = scalar(fx, "beams", 0);
        scene->bokeh = scalar(fx, "bokeh", 0);
        if (fx.contains("origin")) scene->origin = tuple<2>(fx.at("origin"), -1, 2);
    }
    if (source.contains("lights")) {
        const auto& lights = source.at("lights");
        if (!lights.is_array() || lights.size() > 8) throw std::invalid_argument("Expected up to eight 2D lights");
        for (const auto& value : lights) {
            fields(value, {"kind", "vector", "range", "color", "intensity"});
            auto& light = scene->lights.emplace_back();
            light.vector = tuple<3>(value.at("vector"), -100000, 100000);
            light.color = tuple<3>(value.at("color"), 0, 8);
            light.intensity = scalar(value, "intensity", 1, 0, 32);
            if (value.at("kind") == "point" && value.contains("range")) {
                light.range = scalar(value, "range", 0, 1, 100000);
            } else if (value.at("kind") != "directional" || value.contains("range") ||
                       std::hypot(light.vector[0], light.vector[1], light.vector[2]) < 1e-5F) {
                throw std::invalid_argument("Expected point with range or nonzero directional light");
            }
        }
    }
    const auto& items = source.at("items");
    if (!items.is_array() || items.empty() || items.size() > layeredItemLimit)
        throw std::invalid_argument("Expected 1..256 layered 2D items");
    std::set<std::string> ids;
    if (source.contains("particles")) {
        const auto& emitters = source.at("particles");
        if (!emitters.is_array() || emitters.size() > 16)
            throw std::invalid_argument("Expected up to 16 particle emitters");
        unsigned budget = 4096;
        for (const auto& value : emitters) {
            fields(value, {"id", "kind", "count", "depth", "parallax", "seed", "speed", "wind", "size", "color"});
            auto& item = scene->particles.emplace_back();
            item.id = value.at("id").get<std::string>();
            if (!id(item.id) || !ids.insert(item.id).second)
                throw std::invalid_argument("Invalid or repeated particle id: " + item.id);
            using Kind = Layered2DScene::Particle::Kind;
            const auto& kind = value.at("kind");
            if (kind == "rain") item.kind = Kind::Rain;
            else if (kind == "dust") item.kind = Kind::Dust;
            else if (kind == "leaves") item.kind = Kind::Leaves;
            else throw std::invalid_argument("Unknown 2D particle kind");
            const auto integer = [&](const char* field, unsigned fallback, unsigned low, unsigned high) {
                if (!value.contains(field)) return fallback;
                const auto& n = value.at(field);
                if (!n.is_number_integer()) throw std::invalid_argument("Expected an integer emitter parameter");
                number(n, low, high);
                return n.get<unsigned>();
            };
            item.count = integer("count", 64, 1, 1024);
            if (item.count > budget) throw std::invalid_argument("2D particle budget exceeded");
            budget -= item.count;
            item.seed = integer("seed", 0, 0, 65535);
            item.depth = scalar(value, "depth", .5F);
            item.parallax = scalar(value, "parallax", item.depth, -4, 4);
            item.speed = scalar(value, "speed", item.kind == Kind::Rain ? 440.F : 16.F, 0, 4096);
            item.wind = scalar(value, "wind", 0, -4096, 4096);
            item.size = scalar(value, "size", 3, .1F, 128);
            if (value.contains("color")) item.tint = linearTint(value.at("color").get<std::string>());
        }
        std::stable_sort(scene->particles.begin(), scene->particles.end(),
                         [](const auto& a, const auto& b) { return a.depth < b.depth; });
    }
    unsigned draws = 0;
    for (const auto& value : items) {
        fields(value, {"kind", "id", "rect", "image", "normal", "mask", "variants", "color",
                       "depth", "parallax", "rim", "emission", "sway", "breath", "hair", "water", "motionRate", "phase", "flipY"});
        auto& item = scene->items.emplace_back();
        item.id = value.at("id").get<std::string>();
        if (!id(item.id) || !ids.insert(item.id).second)
            throw std::invalid_argument("Invalid or duplicate layered item: " + item.id);
        item.rect = tuple<4>(value.at("rect"), -100000, 100000);
        if (item.rect[2] < 1 || item.rect[3] < 1) throw std::invalid_argument("Invalid 2D bounds: " + item.id);
        if (value.at("kind") == "sprite") {
            item.image = relativeFile(value.at("image"));
            if (value.contains("variants")) {
                const auto& variants = value.at("variants");
                if (!variants.is_array() || variants.size() > 32) throw std::invalid_argument("Invalid 2D variants");
                for (const auto& path : variants) item.variants.push_back(relativeFile(path));
            }
        } else if (value.at("kind") != "rectangle" || value.contains("image") || value.contains("variants"))
            throw std::invalid_argument("Expected a layered rectangle or sprite: " + item.id);
        draws += 1 + static_cast<unsigned>(item.variants.size());
        if (draws > layeredBindingLimit) throw std::invalid_argument("Layered variant budget exceeded");
        if (value.contains("normal")) item.normal = relativeFile(value.at("normal"));
        if (value.contains("mask")) item.mask = relativeFile(value.at("mask"));
        if (value.contains("color")) item.tint = linearTint(value.at("color").get<std::string>());
        item.depth = scalar(value, "depth", 0);
        item.parallax = scalar(value, "parallax", item.depth, -4, 4);
        item.rim = scalar(value, "rim", 0, 0, 8);
        item.emission = scalar(value, "emission", 0, 0, 16);
        item.sway = scalar(value, "sway", 0, 0, 128);
        item.breath = scalar(value, "breath", 0, 0, 128);
        item.flipY = value.value("flipY", false);
        item.deform = {scalar(value, "hair", 0, 0, 128), scalar(value, "water", 0, 0, 128),
                       scalar(value, "motionRate", 1, 0, 16), scalar(value, "phase", 0, -1000, 1000)};
    }
    std::stable_sort(scene->items.begin(), scene->items.end(),
                     [](const auto& a, const auto& b) { return a.depth < b.depth; });
    return scene;
}
}
Scene2D Scene2D::parse(const nlohmann::json& document){
    if (document.is_object() && document.contains("schemaVersion") &&
        document.at("schemaVersion").is_number_integer() && document.at("schemaVersion") == 2) {
        Scene2D scene;
        scene.layers_ = parseLayers(document);
        scene.document_ = document;
        return scene;
    }
    if(!document.is_object()||document.size()!=3||document.at("schemaVersion")!=1||!document.at("size").is_array()||document.at("size").size()!=2||!document.at("items").is_array()||document.at("items").size()>10000)throw std::invalid_argument("Invalid 2D scene schema");
    for(const auto& dimension:document.at("size"))number(dimension,1,8192);
    std::set<std::string> ids;
    for(const auto& item:document.at("items")){
        const auto name=item.at("id").get<std::string>(),kind=item.at("kind").get<std::string>();
        if(!id(name)||!ids.insert(name).second||(kind!="sprite"&&kind!="text"&&kind!="rectangle")||!item.at("rect").is_array()||item.at("rect").size()!=4)throw std::invalid_argument("Invalid 2D item");
        for(std::size_t i=0;i<4;++i)number(item.at("rect")[i],i<2?-100000:1,100000);
        if(item.contains("layer"))number(item.at("layer"),-10000,10000);
        if(item.contains("fontSize"))number(item.at("fontSize"),1,512);
        if(item.contains("color")){const auto color=item.at("color").get<std::string>();if((color.size()!=7&&color.size()!=9)||color[0]!='#'||color.substr(1).find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)throw std::invalid_argument("2D color must be hexadecimal");}
        if(kind=="text"&&item.at("text").get<std::string>().size()>65536)throw std::invalid_argument("2D text budget exceeded");
        if(item.contains("image")){const auto image=item.at("image").get<std::string>();if(image.empty()||image.size()>1024||image.find("..")!=std::string::npos||image.find_first_of(":\\\"'<>\n\r")!=std::string::npos||image.front()=='/')throw std::invalid_argument("2D images require local relative paths");}
        for(const auto& field:item.items())if(field.key()!="id"&&field.key()!="kind"&&field.key()!="rect"&&field.key()!="color"&&field.key()!="layer"&&field.key()!="fontSize"&&field.key()!="image"&&field.key()!="text")throw std::invalid_argument("Unknown 2D item field");
    }
    Scene2D scene;scene.document_=document;return scene;
}
Scene2D Scene2D::load(const std::filesystem::path& path){if(std::filesystem::file_size(path)>8*1024*1024)throw std::invalid_argument("2D document budget exceeded");std::ifstream stream(path);if(!stream)throw std::runtime_error("2D document missing");nlohmann::json document;stream>>document;return parse(document);}
std::vector<std::string> Scene2D::dependencies() const {
    std::set<std::string> files;
    if (layers_) {
        files.insert(layers_->ui);
        files.insert(layers_->rules.begin(), layers_->rules.end());
        for (const auto& item : layers_->items) {
            files.insert({item.image, item.normal, item.mask});
            files.insert(item.variants.begin(), item.variants.end());
        }
    } else {
        for (const auto& item : document_.at("items"))
            if (item.contains("image")) files.insert(item.at("image").get<std::string>());
    }
    files.erase("");
    return {files.begin(), files.end()};
}
std::string Scene2D::toRml()const{
    if (layers_) return "<rml><head></head><body></body></rml>";
    std::ostringstream out;out<<"<rml><head><style>body{font-family:AzureGame;font-size:20px;margin:0;} .item{position:absolute;}</style></head><body>";
    auto items=document_.at("items").get<std::vector<nlohmann::json>>();std::stable_sort(items.begin(),items.end(),[](const auto& a,const auto& b){return a.value("layer",0)<b.value("layer",0);});
    for(const auto& item:items){const auto& rect=item.at("rect");const bool text=item.at("kind")=="text";
        out<<"<div class=\"item\" id=\""<<item.at("id").get<std::string>()<<"\" style=\"left:"<<rect[0].get<double>()<<"px;top:"<<rect[1].get<double>()<<"px;width:"<<rect[2].get<double>()<<"px;height:"<<rect[3].get<double>()<<"px;";
        out<<(text?"color:":"background-color:")<<item.value("color",text?"#ffffff":"#ffffffff")<<";font-size:"<<item.value("fontSize",20)<<"px;\">";
        if(text)out<<escape(item.at("text").get<std::string>());
        else if(item.contains("image"))out<<"<img src=\""<<escape(item.at("image").get<std::string>())<<"\" style=\"width:100%;height:100%;\"/>";
        out<<"</div>";
    }out<<"</body></rml>";return out.str();
}
}

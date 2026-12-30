#include "LayeredStory.hpp"
#include "CaptionTiming.hpp"
#include "LayeredTimeline.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/document/StoryRules.hpp"
#include "StoryLayout.hpp"
#include "assets/Layered2DProjection.hpp"
#include "runtime/Layered2DCommands.hpp"

#include <set>
#include <string_view>

namespace azurerender::story {
using namespace rules;

StoryStage layeredStory(std::shared_ptr<const Layered2DScene> scene) {
    if (!scene) throw std::invalid_argument("Missing layered scene");
    return {[scene=std::move(scene)](const StoryDocument& document) {
        return std::make_shared<const LayeredProjection>(document,*scene);
    },captionTiming};
}

bool hasLayeredTracks(const IStoryProjection& projection) { return projection.tracks()==&layeredTracks(); }

const TimelineCodec* LayeredProjection::tracks() const { return &layeredTracks(); }

double LayeredProjection::extent(const Json& line) const {
    if (line.contains("command")) return 0;
    double result = line.value("transition",0.);
    if (line.contains("audio"))
        for (const auto& cue : line.at("audio"))
            result = std::max(result, cue.value("start",0.) + cue.value("duration",0.));
    if (line.contains("transitionEffect")) {
        const auto& fx = line.at("transitionEffect");
        result = std::max(result, fx.value("start", 0.) + fx.value("duration", line.value("transition", 0.)));
    }
    if (line.contains("tracks"))
        for (const auto& t : line.at("tracks")) result = std::max(result, t.at("end").get<double>());
    return std::min(86400.,std::max(result,lastLayeredKey(line)));
}

LayeredProjection::LayeredProjection(const StoryDocument& document,const Layered2DScene& scene,
                                     std::shared_ptr<const narrative::NarrativeProgram> program)
    : program_(std::move(program)) {
    const auto& s = document.value();
    validatePresentation(document);
    if (s.value("storyVersion",1)==2) validateCast(s,scene);
    require(s.at("presets").is_object(),"Expected visual presets");
    for (const auto& [name, rows] : s.at("presets").items()) {
        require(label(name) && rows.is_array() && !rows.empty() && rows.size() < 320, "Invalid visual preset");
        Layered2DState scratch;
        if (std::any_of(rows.begin(),rows.end(),[](const auto& row){return row.is_array() && !row.empty() && row[0]=="frame";}))
            throw std::invalid_argument("The layout owns the cast frame");
        applyLayered2DCommands(scene, scratch, rows);
        require(!scratch.seconds && !scratch.transition && rows.back().at(0) != "regions",
                "Time, UI regions and transitions are reserved for the story sampler");
    }
    if (s.contains("hotspots")) {
        for (const auto& hotspot : s.at("hotspots")) {
            require(Layered2DProjection::valid(hotspot.at("rect").get<Layered2DProjection::Rect>(),scene.size),
                    "Exploration region outside the scene");
            if (hotspot.contains("layer"))
                require(std::any_of(scene.items.begin(), scene.items.end(), [&](const auto& layer) {
                    return layer.id == hotspot.at("layer");
                }), "Unknown exploration layer");
        }
    }
    for (const auto& line : s.at("nodes")) {
        if (line.contains("command")) continue;
        if (line.contains("transitionEffect")) {
            const auto& effect = line.at("transitionEffect");
            fields(effect, {"kind", "start", "duration", "rule", "amount", "softness"});
            const auto mode = Layered2DTransition::parse(effect.at("kind").get<std::string>());
            const auto rule = effect.value("rule", "");
            const auto length = effect.value("duration", line.value("transition", 0.));
            require(number(length, 0, 86400) && number(effect.value("start", 0.), 0, 86400 - length) &&
                    number(effect.value("amount", 1.), 0, 1) && number(effect.value("softness", .06), .001, .5),
                    "Invalid transition timing or intensity");
            require(rule.empty() ? mode != Layered2DTransition::Mode::Wipe :
                    std::find(scene.rules.begin(), scene.rules.end(), rule) != scene.rules.end(),
                    "Wipe textures must be declared in the 2D scene");
        }
        validateTimeline(s,line);
        validateNode(s,scene,line,document.textEnd(line.at("id")));
    }
}

void LayeredProjection::validateCast(const Json& value_,const Layered2DScene& scene) {
    const auto& skin = value_.at("skin");
    fields(skin, {"root", "ui", "themes", "theme", "colors", "layout"});
    require(key(skin.at("root")) && !scene.ui.empty() && skin.at("ui") == scene.ui, "Story skin must match the layered UI");
    const auto& themes = skin.at("themes");
    require(themes.is_array() && !themes.empty() && themes.size() <= 32, "Expected available themes");
    std::set<std::string> known;
    for (const auto& theme : themes) require(key(theme) && known.insert(theme).second, "Invalid or repeated theme");
    require(known.count(skin.at("theme")), "Invalid default theme");
    const auto& colors = skin.at("colors");
    require(colors.is_object() && colors.size() <= 64, "Invalid skin palette");
    for (const auto& [name, v] : colors.items()) {
        const auto hex = v.get<std::string>();
        require(key(name) && hex.size() == 7 && hex.front() == '#' &&
                hex.find_first_not_of("abcdefABCDEF0123456789", 1) == std::string::npos, "Invalid nameplate color");
    }
    if (skin.contains("layout")) {
        const auto& layout = skin.at("layout");
        fields(layout, {"dialogMargin", "nameplateMargin", "choiceMargin", "fontScale", "panelOpacity",
                        "boxes", "targets", "actorReference"});
        const StoryLayout checked(value_);
        for (const auto* keyName : {"dialogMargin", "nameplateMargin", "choiceMargin"})
            if (layout.contains(keyName)) {
                const auto& margin = layout.at(keyName);
                require(margin.is_array() && margin.size() == 4 &&
                        std::all_of(margin.begin(), margin.end(), [](const auto& v) { return number(v, -2048, 2048); }),
                        "Invalid skin margin");
            }
        if (layout.contains("fontScale")) require(number(layout.at("fontScale"), .25, 4), "Invalid skin font scale");
        if (layout.contains("panelOpacity")) require(number(layout.at("panelOpacity"), 0, 1), "Invalid skin opacity");
    }
    const auto& cast = value_.at("cast");
    require(cast.is_object() && cast.size() <= 128, "Invalid cast registry");
    std::map<std::string, std::size_t> available;
    for (const auto& layer : scene.items) available.emplace(layer.id, layer.variants.size());
    std::set<std::string> claimed;
    for (const auto& [id, actor] : cast.items()) {
        fields(actor, {"name", "color", "layers", "expressions", "blink", "mouth"});
        const auto& layers = actor.at("layers");
        const auto& expressions = actor.at("expressions");
        require(key(id) && label(actor.at("name")) && colors.contains(actor.at("color").get<std::string>()) &&
                layers.is_array() && !layers.empty() && layers.size() <= 32 &&
                expressions.is_object() && !expressions.empty() && expressions.size() <= 128, "Invalid actor: " + id);
        for (const auto& item : layers) require(available.count(item) && claimed.insert(item).second,
                                                "Unknown or shared cast layer");
        for (const auto& [name, face] : expressions.items()) {
            require(key(name) && face.is_object() && !face.empty(), "Invalid expression");
            for (const auto& [item, variant] : face.items())
                require(std::find(layers.begin(), layers.end(), item) != layers.end() && variant.is_number_integer() &&
                        number(variant, 0, static_cast<double>(available.at(item))), "Unknown expression variant: " + item);
        }
        for (const auto* action : {"blink", "mouth"}) {
            if (!actor.contains(action)) continue;
            const auto& cycle = actor.at(action);
            require(expressions.contains(cycle.at("expression").get<std::string>()), "Unknown cast expression");
            if (std::string_view(action) == "blink") {
                fields(cycle, {"period", "expression", "closedFor"});
                require(number(cycle.at("period"), .001, 86400) &&
                        number(cycle.at("closedFor"), 0, cycle.at("period")), "Invalid blink length");
            } else {
                fields(cycle, {"period", "expression", "threshold", "peak", "peakExpression"});
                const double threshold = cycle.value("threshold", .018);
                require((!cycle.contains("period") || number(cycle.at("period"), .001, 86400)) &&
                        number(threshold, .0001, 1) && cycle.contains("peak") == cycle.contains("peakExpression"),
                        "Invalid speech gate");
                if (cycle.contains("peak"))
                    require(number(cycle.at("peak"), .0001, 1) && cycle.at("peak") > threshold &&
                            expressions.contains(cycle.at("peakExpression").get<std::string>()), "Invalid speech peak");
            }
        }
    }
    castLayers_.assign(claimed.begin(), claimed.end());
}

} // namespace azurerender::story

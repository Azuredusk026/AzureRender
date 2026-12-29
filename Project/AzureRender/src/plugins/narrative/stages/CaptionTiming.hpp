#pragma once

#include "plugins/narrative/document/StoryStage.hpp"
#include "runtime/UiCaption.hpp"

#include <utility>

namespace azurerender::story {
// Keep the engine caption parser on the presentation side. Text and choices
// must use the same interpolation and pause rules as the attached player.
inline StoryStage::TextClock captionTiming(const nlohmann::json& document,double speed) {
    if (!document.contains("player") || !document.at("player").value("richText",false)) return {};
    UiCaption::Fields fields;
    if (document.contains("variables")) {
        for (const auto& [name,variable] : document.at("variables").items())
            fields.emplace(name,variable.is_string() ? variable.get<std::string>() : variable.dump());
    }
    return [fields=std::move(fields),speed](const nlohmann::json& line) {
        if (line.contains("choices"))
            for (const auto& choice : line.at("choices")) UiCaption(choice.at("text").get<std::string>(),fields);
        return UiCaption(line.at("text").get_ref<const std::string&>(),fields).duration(speed);
    };
}
} // namespace azurerender::story

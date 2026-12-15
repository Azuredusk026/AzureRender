#include "extensions/SceneSettings.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender {

std::uint32_t SceneOption::read(const SceneSettings& settings) const {
    for (const auto& value : settings.values_)
        if (value.first == field) return value.second;
    return defaultValue;
}

void SceneOption::write(SceneSettings& settings, std::uint32_t value) const {
    if (value >= choices.size()) throw std::invalid_argument("Invalid scene option: " + field);
    auto& values = settings.values_;
    const auto it = std::find_if(values.begin(), values.end(),
        [&](const auto& entry) { return entry.first == field; });
    if (value == defaultValue) {
        if (it != values.end()) values.erase(it);
    } else if (it != values.end()) {
        it->second = value;
    } else {
        values.emplace_back(field, value);
    }
}

void SceneOption::parse(SceneSettings& settings, std::string_view value) const {
    const auto it = std::find(choices.begin(), choices.end(), value);
    if (it == choices.end()) throw std::invalid_argument(flag + " expects " + alternatives());
    write(settings, static_cast<std::uint32_t>(it - choices.begin()));
}

std::string SceneOption::alternatives() const {
    std::string result;
    for (const auto& choice : choices) {
        if (!result.empty()) result += '|';
        result += choice;
    }
    return result;
}

void SceneSettingsRegistry::add(SceneOption option) {
    const auto token = [](const std::string& name) {
        return !name.empty() && name.find_first_of(" \t\r\n|") == std::string::npos;
    };
    if (!token(option.field) || option.field == "sceneRenderer" || !token(option.flag)
        || option.flag.size() <= 2 || option.flag.compare(0, 2, "--") != 0
        || !option.sinceVersion || option.defaultValue >= option.choices.size()
        || (!option.overlayKey.empty() && (!token(option.overlayKey) || option.description.empty())))
        throw std::invalid_argument("Invalid scene option registration: " + option.field);
    for (auto it = option.choices.begin(); it != option.choices.end(); ++it)
        if (!token(*it) || std::find(option.choices.begin(), it, *it) != it)
            throw std::invalid_argument("Invalid scene choice: " + option.field);
    for (const auto& other : options_)
        if (option.field == other.field || option.flag == other.flag
            || (!option.overlayKey.empty() && option.overlayKey == other.overlayKey))
            throw std::invalid_argument("Duplicate scene option: " + option.field);
    options_.push_back(std::move(option));
}

const SceneOption* SceneSettingsRegistry::findFlag(std::string_view flag) const {
    for (const auto& option : options_)
        if (option.flag == flag) return &option;
    return nullptr;
}

void SceneSettingsRegistry::validate(const SceneSettings& settings) const {
    for (const auto& value : settings.values_) {
        const auto option = std::find_if(options_.begin(), options_.end(),
            [&](const SceneOption& entry) { return entry.field == value.first; });
        if (option == options_.end() || value.second >= option->choices.size())
            throw std::invalid_argument("Unsupported scene option: " + value.first);
    }
}

void SceneSettingsRegistry::migrate(SceneSettings& settings, std::uint32_t sourceVersion) const {
    for (const auto& option : options_)
        if (sourceVersion < option.sinceVersion) option.write(settings, option.defaultValue);
}

} // namespace azurerender

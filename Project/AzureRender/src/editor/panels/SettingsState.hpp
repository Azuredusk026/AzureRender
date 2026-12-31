#pragma once

#include "editor/EditorSession.hpp"
#include "runtime/ProjectSettings.hpp"

namespace azurerender {

// Owned by one editor layer. Follow explicit assignments, not the effective
// value, which may be masked by command-line or session overrides.
class SettingsState {
public:
    bool sync(EditorSession& session) {
        const auto fields = session.settings().descriptionSnapshot();
        const auto& context = session.context();
        const bool sameProject = context.isProject() ? context.project().file == project_ : project_.empty();
        if (fields == fields_ && sameProject) return false;

        auto preferences = Json::object();
        current_ = Json::object();
        restartPending_ = false;
        for (const auto& [name, field] : fields->items()) {
            if (!field.at("persistent").get<bool>() || field.at("readOnly").get<bool>()) continue;
            const auto& layers = field.at("layers");
            if (layers.contains("user-file")) preferences[name] = layers.at("user-file");
            if (!projectSetting(name)) continue;
            // Staged presets stay outside the live renderer even after saving.
            if (field.value("projectRestart", false)) {
                const auto& value = field.at("restartProjectValue");
                if (!value.is_null()) current_[name] = value;
                restartPending_ |= field.value("restartChanged", false);
            } else if (layers.contains("project")) {
                current_[name] = layers.at("project");
            }
        }
        const bool savePreferences = fields_ && preferences_ != preferences;
        if (!fields_ || !sameProject) {
            project_ = context.isProject() ? context.project().file : std::filesystem::path{};
            saved_ = current_;
            diagnostic.clear();
        }
        fields_ = fields;
        preferences_ = std::move(preferences);
        return savePreferences;
    }

    bool dirty() const { return current_ != saved_; }
    bool restartPending() const { return restartPending_; }
    void save(EditorSession& session) {
        if (!session.edit("settings.project-save")) {
            diagnostic = session.lastError();
            return;
        }
        accept(session);
    }
    void restore(EditorSession& session) {
        const auto result = loadProjectSettings(session.settings(), session.context().project());
        if (!result.passed) {
            diagnostic = result.diagnostic;
            return;
        }
        session.settings().applyPending();
        accept(session);
    }
    bool show(EditorSettingsPage page) {
        if (page == page_) return false;
        diagnostic.clear();
        page_ = page;
        return true;
    }
    std::string diagnostic, preferenceSaveError;

private:
    using Json = nlohmann::json;
    std::shared_ptr<const Json> fields_;
    std::filesystem::path project_;
    Json preferences_, current_, saved_;
    bool restartPending_ = false;
    EditorSettingsPage page_ = EditorSettingsPage::Preferences;

    void accept(EditorSession& session) {
        sync(session);
        saved_ = current_;
        diagnostic.clear();
    }
};

}

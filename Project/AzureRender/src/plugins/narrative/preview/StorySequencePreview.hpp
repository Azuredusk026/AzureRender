#pragma once

#include "plugins/narrative/document/StoryDocument.hpp"
#include "editor/plugins/EditorPreview.hpp"

#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace azurerender {
namespace narrative { class IStageView; }

// Document-local inspection. Only the published visual state crosses into the
// frame. Seeking cannot initialize scripts, dispatch events, play audio or save.
class StorySequencePreview final {
public:
    using Node = story::StoryDocument::Node;
    struct Cursor {
        std::string id;
        double seconds = 0;
        // An explicit branch wins over outline order. Negative time selects its last key.
        std::string origin, mode, rule;
        double originTime = -1;
        bool mesh = true, particles = true;
    };
    void setDiagnostic(const std::string& message) { error_ = message; }
    void load(std::shared_ptr<const Layered2DScene> scene, nlohmann::json value,
              story::StoryDocument::Catalog catalog = {});
    void loadProgram(std::shared_ptr<const Layered2DScene> scene,nlohmann::json value,
                     story::StoryDocument::Catalog catalog, story::StoryStage projection);
    void bind(std::shared_ptr<narrative::IStageView> view);
    SceneViewSample sceneFrame() const { return sceneFrame_; }
    // Replace authored data while retaining stage bindings and cursor.
    // The new document is validated before the published frame changes.
    void reload(nlohmann::json story);
    void reload(nlohmann::json story, const Cursor& position);
    void resample(const Cursor& saved);
    void seek(const Cursor& position);
    const std::vector<Node>& nodes() const;
    const Cursor& cursor() const { return cursor_; }
    const std::string& error() const { return error_; }
    const auto& frame() const { return frame_; }
    bool layeredTools() const;
    const auto& graph() const noexcept { return story_; }
    const nlohmann::json* value() const noexcept { return story_ ? &story_->value() : nullptr; }
    const std::shared_ptr<const Layered2DScene>& scene() const noexcept { return scene_; }
    nlohmann::json describe() const;

private:
    std::shared_ptr<const Layered2DScene> scene_;
    std::shared_ptr<const story::StoryDocument> story_;
    std::shared_ptr<narrative::IStageView> view_;
    story::StoryStage programProjection_;
    SceneViewSample sceneFrame_;
    std::string camera_;
    Cursor cursor_;
    std::string error_;
    std::shared_ptr<const Layered2DState> frame_;
};
} // namespace azurerender

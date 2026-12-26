#pragma once

#include "assets/Layered2DState.hpp"

#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace azurerender {
class EditorContext;

// Document-local inspection. Only the published visual state crosses into the
// frame. Seeking cannot initialize scripts, dispatch events, play audio or save.
class LayeredSequencePreview final {
public:
    struct Node { std::string id; double duration; };
    struct Cursor { std::string id; double seconds = 0; };
    void bind(const EditorContext& context, std::shared_ptr<const Layered2DScene> scene);
    void load(std::shared_ptr<const Layered2DScene> scene, nlohmann::json story);
    void seek(const Cursor& position);
    const std::vector<Node>& nodes() const { return nodes_; }
    const Cursor& cursor() const { return cursor_; }
    const std::string& error() const { return error_; }
    const auto& frame() const { return frame_; }
    nlohmann::json describe() const;

private:
    std::shared_ptr<const Layered2DScene> scene_;
    nlohmann::json story_;
    std::vector<Node> nodes_;
    Cursor cursor_;
    std::string error_;
    std::shared_ptr<const Layered2DState> frame_;
};
} // namespace azurerender

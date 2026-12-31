#pragma once
#include "../UiDocument.hpp"
#include "../preview/MockBindings.hpp"
#include "../preview/PreviewPainter.hpp"
#include "editor/plugins/EditorPluginUi.hpp"

namespace azurerender::ui_editor {
struct Canvas {
    struct Drag {
        std::uint64_t generation;
        Key key;
        int handle;
        Point origin;
        Measurement original;
        Rect draft;
        std::vector<Rect> targets;
        Guides guides;
    };

    int width = 1280, height = 720;
    float density = 1;
    bool enabled = true, snap = true, guides = true;
    PreviewFrame frame;
    MockBindings mock;
    std::array<char, 1024> mockFile{"assets:/bindings.json"};
    std::string error;
    std::optional<Drag> drag;
    std::string sheet, selector;
    std::string atlasKey, lastDecorator, outer, inner, edges;

    void configure(const Json& args);
    void sync(EditorSession&);
    void draw(EditorSession&, const EditorViewportCanvas&);
    void endFrame(EditorSession&);
    Json describe(const UiDocument&, bool details) const;
    Json placement(const UiDocument&, const Rect&, const Anchor&) const;
    const Anchor& current(const UiDocument&) const;
    void invalidate();
private:
    PreviewPainter painter_;
    std::uint64_t rendered_ = 0;
    std::string source_;
    int drawn_ = -1;
    void pointer(EditorSession&, const EditorViewportCanvas&, Point origin, float scale);
    void rebuild(EditorSession&, const UiDocumentModel&);
};

Canvas& canvas(EditorSession&);
void registerCanvas(EditRegistry&, EditorSession&);
} // namespace azurerender::ui_editor

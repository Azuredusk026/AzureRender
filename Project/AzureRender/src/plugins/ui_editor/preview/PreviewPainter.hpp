#pragma once
#include "NativePreview.hpp"
#include <imgui.h>

namespace azurerender::ui_editor {

// Store native texture regions in the active ImGui atlas. The backend owns
// upload and GPU retirement. IDs are released when the document is closed.
class PreviewPainter {
public:
    PreviewPainter() = default;
    PreviewPainter(const PreviewPainter&) = delete;
    PreviewPainter& operator=(const PreviewPainter&) = delete;
    ~PreviewPainter();
    void draw(const PreviewFrame&, Point origin, float scale);
    void clear();
private:
    struct Cached {
        std::shared_ptr<const Texture> texture;
        ImFontAtlasRectId region = ImFontAtlasRectId_Invalid;
    };
    ImFontAtlas* atlas_ = nullptr;
    std::vector<Cached> cache_;
    ImFontAtlasRectId upload(const Texture&);
};
} // namespace azurerender::ui_editor

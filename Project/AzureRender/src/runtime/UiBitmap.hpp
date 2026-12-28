#pragma once
#include "runtime/UiSnapshot.hpp"
#include <RmlUi/Core.h>
#include <RmlUi/Core/CallbackTexture.h>
#include <RmlUi/Core/MeshUtilities.h>

namespace azurerender {
// Unlike file textures these pixels belong to one element, not the global URL
// cache. Replacing an occupied slot releases its old texture through RmlUi.
class UiBitmap final : public Rml::Element {
public:
    explicit UiBitmap(const Rml::String& tag) : Element(tag) {}
    bool replace(std::string_view encoded) {
        if (encoded.empty()) {
            texture_ = {};
            return true;
        }
        auto pixels = ui_snapshot::decode(encoded);
        if (pixels.empty()) return false;
        setPixels(ui_snapshot::width, ui_snapshot::height, std::move(pixels));
        return true;
    }
    void setPixels(int width, int height, std::vector<std::uint8_t> pixels) {
        texture_ = GetRenderManager()->MakeCallbackTexture(
            [width, height, bytes=std::move(pixels)](const Rml::CallbackTextureInterface& output) {
                return output.GenerateTexture({bytes.data(), bytes.size()}, {width, height});
            });
    }
private:
    void OnRender() override {
        if (!texture_) return;
        auto size = GetBox().GetSize(Rml::BoxArea::Content);
        if (size.x <= 0 || size.y <= 0) return;
        if (size != size_ || !quad_) {
            Rml::Mesh mesh;
            Rml::MeshUtilities::GenerateQuad(mesh, {}, size, {255,255,255,255}, {0,0}, {1,1});
            quad_ = GetRenderManager()->MakeGeometry(std::move(mesh));
            size_ = size;
        }
        quad_.Render(GetAbsoluteOffset(Rml::BoxArea::Content), texture_);
    }
    Rml::Vector2f size_{};
    Rml::Geometry quad_;
    Rml::CallbackTexture texture_;
};
} // namespace azurerender

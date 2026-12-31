#pragma once
#include "NativePreview.hpp"
#include <RmlUi/Core/Matrix4.h>
#include <RmlUi/Core/RenderInterface.h>

namespace azurerender::ui_editor {
class GeometryRecorder final : public Rml::RenderInterface {
public:
    GeometryRecorder(const PreviewRequest& request, PreviewFrame& result);
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override;
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override;
    Rml::TextureHandle LoadTexture(Rml::Vector2i&, const Rml::String&) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override;
    void ReleaseTexture(Rml::TextureHandle) override;
    void EnableScissorRegion(bool value) override { clipping_ = value; }
    void SetScissorRegion(Rml::Rectanglei region) override;
    void SetTransform(const Rml::Matrix4f* transform) override;
private:
    struct Buffer {
        Rml::Span<const Rml::Vertex> vertices;
        Rml::Span<const int> indices;
    };
    const PreviewRequest& request_;
    PreviewFrame& result_;
    Rect scissor_{};
    bool clipping_ = false;
    Rml::Matrix4f transform_ = Rml::Matrix4f::Identity();
    std::map<Rml::CompiledGeometryHandle, Buffer> buffers_;
    std::map<Rml::TextureHandle, std::shared_ptr<Texture>> textures_;
    std::uintptr_t serial_ = 0;
};
} // namespace azurerender::ui_editor

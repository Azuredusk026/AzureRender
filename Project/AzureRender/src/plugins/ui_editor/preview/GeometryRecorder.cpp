#include "GeometryRecorder.hpp"
#include "assets/image/ImageCodec.hpp"
#include "runtime/Project.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::ui_editor {
namespace {
std::uint8_t straight(std::uint8_t channel, std::uint8_t alpha) {
    if (alpha == 255 || alpha == 0) return channel;
    return static_cast<std::uint8_t>(std::min(255, (int(channel) * 255 + alpha / 2) / alpha));
}
} // namespace

GeometryRecorder::GeometryRecorder(const PreviewRequest& request, PreviewFrame& result)
    : request_(request), result_(result) {}

Rml::CompiledGeometryHandle GeometryRecorder::CompileGeometry(
        Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
    buffers_.emplace(++serial_, Buffer{vertices, indices});
    return serial_;
}
void GeometryRecorder::ReleaseGeometry(Rml::CompiledGeometryHandle handle) { buffers_.erase(handle); }

void GeometryRecorder::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation,
                                      Rml::TextureHandle texture) {
    const auto& data = buffers_.at(handle);
    auto& mesh = result_.meshes.emplace_back();
    mesh.clip = clipping_ ? scissor_ : Rect{0, 0, float(request_.width), float(request_.height)};
    if (texture) mesh.texture = textures_.at(texture);
    mesh.indices.assign(data.indices.begin(), data.indices.end());
    mesh.vertices.reserve(data.vertices.size());
    for (const auto& source : data.vertices) {
        const auto xy = source.position + translation;
        const auto p = transform_ * Rml::Vector4f(xy.x, xy.y, 0, 1);
        const auto w = std::abs(p.w) > .00001f ? p.w : 1.f;
        const auto c = source.colour;
        mesh.vertices.push_back({{p.x / w, p.y / w}, {source.tex_coord.x, source.tex_coord.y},
            {straight(c.red, c.alpha), straight(c.green, c.alpha), straight(c.blue, c.alpha), c.alpha}});
    }
}
void GeometryRecorder::SetTransform(const Rml::Matrix4f* transform) {
    transform_ = transform ? *transform : Rml::Matrix4f::Identity();
}
void GeometryRecorder::SetScissorRegion(Rml::Rectanglei r) {
    scissor_ = {float(r.Left()), float(r.Top()), float(r.Width()), float(r.Height())};
}

Rml::TextureHandle GeometryRecorder::GenerateTexture(Rml::Span<const Rml::byte> data, Rml::Vector2i size) {
    if (size.x <= 0 || size.y <= 0 || data.size() != std::size_t(size.x) * size.y * 4) return 0;
    auto texture = std::make_shared<Texture>();
    texture->width = size.x;
    texture->height = size.y;
    auto& pixels = texture->pixels;
    pixels.assign(data.begin(), data.end());
    for (std::size_t i = 0; i < pixels.size(); i += 4)
        for (std::size_t j = 0; j < 3; ++j) pixels[i+j] = straight(pixels[i+j], pixels[i+3]);
    textures_.emplace(++serial_, std::move(texture));
    return serial_;
}
Rml::TextureHandle GeometryRecorder::LoadTexture(Rml::Vector2i& size, const Rml::String& source) {
    try {
        const auto sep = source.find(":/");
        auto path = sep != std::string::npos && sep > 1 ? request_.project.resolve(source) : std::filesystem::u8path(source);
        if (path.is_relative()) path = request_.files.path.parent_path() / path;
        auto image = decodeImageFile(path);
        if (!image.width || !image.height || image.width > 8192 || image.height > 8192)
            throw std::invalid_argument("Image outside the UI texture budget");
        auto texture = std::make_shared<Texture>();
        size = {static_cast<int>(image.width), static_cast<int>(image.height)};
        texture->width = size.x;
        texture->height = size.y;
        texture->pixels = convertImageToRgba8(std::move(image)).pixels;
        textures_.emplace(++serial_, std::move(texture));
        return serial_;
    } catch (const std::exception& error) {
        if (result_.warnings.size() < 8) result_.warnings.push_back(source + ": " + error.what());
        return 0;
    }
}
void GeometryRecorder::ReleaseTexture(Rml::TextureHandle handle) { textures_.erase(handle); }
} // namespace azurerender::ui_editor

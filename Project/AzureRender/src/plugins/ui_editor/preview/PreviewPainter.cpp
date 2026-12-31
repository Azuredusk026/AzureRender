#include "PreviewPainter.hpp"
#include <algorithm>
#include <cstring>

namespace azurerender::ui_editor {

PreviewPainter::~PreviewPainter() { clear(); }

void PreviewPainter::clear() {
    if (atlas_ && ImGui::GetCurrentContext() && ImGui::GetIO().Fonts == atlas_) {
        for (const auto& entry : cache_)
            if (entry.region != ImFontAtlasRectId_Invalid) atlas_->RemoveCustomRect(entry.region);
    }
    cache_.clear();
    atlas_ = nullptr;
}

ImFontAtlasRectId PreviewPainter::upload(const Texture& texture) {
    const int w = texture.width, h = texture.height;
    if (!atlas_->TexData || atlas_->TexData->Format != ImTextureFormat_RGBA32 ||
        w + 2 > atlas_->TexMaxWidth || h + 2 > atlas_->TexMaxHeight) return ImFontAtlasRectId_Invalid;
    ImFontAtlasRect rect;
    const auto region = atlas_->AddCustomRect(w + 2, h + 2, &rect);
    if (region == ImFontAtlasRectId_Invalid) return region;
    // Pad all four edges, so bilinear filtering cannot sample an adjacent glyph.
    for (int y = -1; y <= h; ++y) {
        auto* dst = static_cast<unsigned char*>(atlas_->TexData->GetPixelsAt(rect.x, rect.y + y + 1));
        auto* src = texture.pixels.data() + std::clamp(y, 0, h - 1) * w * 4;
        std::memcpy(dst, src, 4);
        std::memcpy(dst + 4, src, w * 4);
        std::memcpy(dst + (w + 1) * 4, src + (w - 1) * 4, 4);
    }
    return region;
}

void PreviewPainter::draw(const PreviewFrame& frame, Point origin, float scale) {
    auto* draw = ImGui::GetWindowDrawList();
    auto* atlas = ImGui::GetIO().Fonts;
    if (atlas_ != atlas) clear();
    atlas_ = atlas;
    std::map<const Texture*, ImFontAtlasRectId> regions;
    std::vector<Cached> current;
    for (const auto& mesh : frame.meshes) {
        if (!mesh.texture || regions.count(mesh.texture.get())) continue;
        const auto& t = *mesh.texture;
        auto found = std::find_if(cache_.begin(), cache_.end(), [&](const Cached& e) {
            return e.texture == mesh.texture || (e.texture->width == t.width && e.texture->height == t.height &&
                                                 e.texture->pixels == t.pixels);
        });
        auto region = ImFontAtlasRectId_Invalid;
        if (found != cache_.end()) {
            region = found->region;
            cache_.erase(found);
        } else region = upload(t);
        regions[&t] = region;
        current.push_back({mesh.texture, region});
    }
    for (const auto& entry : cache_)
        if (entry.region != ImFontAtlasRectId_Invalid) atlas->RemoveCustomRect(entry.region);
    cache_ = std::move(current);

    const auto point = [&](float x, float y) { return ImVec2(origin[0] + x * scale, origin[1] + y * scale); };
    draw->PushTexture(atlas->TexRef);
    for (const auto& mesh : frame.meshes) {
        if (!usable(mesh.clip) || mesh.indices.empty()) continue;
        ImFontAtlasRect rect;
        if (mesh.texture) {
            const auto id = regions.at(mesh.texture.get());
            if (id == ImFontAtlasRectId_Invalid || !atlas->GetCustomRect(id, &rect)) continue;
        }
        const auto& r = mesh.clip;
        draw->PushClipRect(point(r[0], r[1]), point(r[0] + r[2], r[1] + r[3]), true);
        // Split at triangle boundaries to support ImDrawIdx builds with 16-bit indices.
        for (std::size_t start = 0; start < mesh.indices.size();) {
            const auto count = static_cast<int>(std::min<std::size_t>(mesh.indices.size() - start, 32766));
            draw->PrimReserve(count, count);
            for (int i = 0; i < count; ++i) {
                const auto& v = mesh.vertices[mesh.indices[start++]];
                const auto& c = v.color;
                ImVec2 uv = atlas->TexUvWhitePixel;
                if (mesh.texture) {
                    uv.x = (rect.x + 1.f + std::clamp(v.uv[0], 0.f, 1.f) * (rect.w - 2)) * atlas->TexUvScale.x;
                    uv.y = (rect.y + 1.f + std::clamp(v.uv[1], 0.f, 1.f) * (rect.h - 2)) * atlas->TexUvScale.y;
                }
                draw->PrimVtx(point(v.position[0], v.position[1]), uv, IM_COL32(c[0], c[1], c[2], c[3]));
            }
        }
        draw->PopClipRect();
    }
    draw->PopTexture();
}
} // namespace azurerender::ui_editor

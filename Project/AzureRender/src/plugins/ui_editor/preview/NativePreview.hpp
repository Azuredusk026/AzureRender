#pragma once
#include "../layout/Layout.hpp"
#include "../UiFiles.hpp"
#include <cstdint>
#include <memory>

namespace azurerender::ui_editor {

struct Texture {
    int width{}, height{};
    std::vector<std::uint8_t> pixels;
};
struct Vertex {
    Point position, uv;
    std::array<std::uint8_t, 4> color;
};
struct Mesh {
    Rect clip;
    std::vector<Vertex> vertices;
    std::vector<int> indices;
    std::shared_ptr<const Texture> texture;
};
struct PreviewFrame {
    std::map<Key, Measurement> boxes;
    std::vector<Key> order;
    std::vector<Mesh> meshes;
    std::vector<std::string> warnings;
    const Measurement* find(Key key) const;
};

struct MockBindings;
struct PreviewRequest {
    const Project& project;
    const UiFiles& files;
    const UiDocumentModel& model;
    int width, height;
    float density;
    const MockBindings* mock = nullptr;
};

// A native RmlUi pass produces a retained display list. No RmlUi or renderer
// pointers cross the callback boundary, including when Play takes ownership.
PreviewFrame renderPreview(const PreviewRequest& request);
} // namespace azurerender::ui_editor

#pragma once

#include <array>
#include <filesystem>
#include <vector>
#include <optional>
#include <nlohmann/json.hpp>

namespace azurerender {
class EditorContext;
struct SceneNode;
namespace vfx_editor {
using Json = nlohmann::json;
struct Key {
    float time, size;
    std::array<float,4> color;
};
struct Pool {
    int slots = 24, frames = 8, columns = 1, rows = 1;
    std::string geometry = "quad", texture;
    std::vector<Key> keys{{0,1,{1,.6F,.15F,1}}, {1,.55F,{.15F,.45F,1,1}}};

    Json encode() const;
    static Pool parse(const Json&);
    Key sample(float time) const;
};

struct PoolInfo {
    std::size_t roots = 0;
    std::optional<Pool> recipe;
    std::string asset, reference;
};

// One validated layout per document. Geometry and textures stay in the renderer.
class PoolCache {
public:
    const PoolInfo& inspect(const EditorContext&, const SceneNode&);
    void validateClip(int index) const;
private:
    std::filesystem::path path_;
    std::uint64_t version_ = 0;
    PoolInfo info_;
};

std::string generatePool(EditorContext&, const Pool&);
void replacePool(EditorContext&, const Pool&);
}
}

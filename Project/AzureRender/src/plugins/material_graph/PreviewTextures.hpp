#pragma once
#include "editor/preview/DeveloperServices.hpp"
#include <imgui.h>
#include <map>

namespace azurerender::material_graph {
class PreviewTextures {
public:
    ~PreviewTextures();
    ImTextureID sample(const DeveloperServices&,std::uint64_t handle);
    void collect();
private:
    struct Binding {
        VkDescriptorSet descriptor{};
        VkImageView image{};
        std::uint64_t submission{};
    };
    std::map<std::uint64_t,Binding> entries_;
    std::function<nlohmann::json()> report_;
    ImGuiContext* context_ = nullptr;
    void* backend_ = nullptr;
};
}

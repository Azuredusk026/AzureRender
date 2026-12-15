#include "assets/GltfLoader.hpp"

#include <nlohmann/json.hpp>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void check(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(operation);
}

void checkMaterials() {
    const std::string document = R"({
        "asset":{"version":"2.0"},
        "materials":[
            {"name":"swatch","alphaMode":"MASK","alphaCutoff":0.375,"doubleSided":true,
             "pbrMetallicRoughness":{"baseColorFactor":[0.25,0.5,0.75,0.8],
                                     "roughnessFactor":0.25,"metallicFactor":0.75}},
            {"name":"white"}
        ]})";
    auto materials = loadEmbeddedGltfMaterials(document);
    check(materials.size() == 2, "Material-only import must preserve the authored table");
    const auto& m = materials.at(0);
    check(m.name == "swatch" && materials.at(1).name == "white", "Material order");
    check(m.alphaMode == AssetAlphaMode::Mask && m.doubleSided && m.alphaCutoff == 0.375F, "Coverage");
    check(m.baseColorWidth == 2 && m.baseColorHeight == 2 && m.baseColorPixels.size() == 16, "Solid color");
    const std::vector<std::uint8_t> encoded{137, 188, 225, 204};
    for (std::size_t i = 0; i < m.baseColorPixels.size(); ++i)
        check(m.baseColorPixels[i] == encoded[i % 4], "Color transfer or alpha");
    check(m.metallicRoughnessPixels.at(1) == 64 && m.metallicRoughnessPixels.at(2) == 191, "PBR channels");
    check(!m.normalTexturePresent && materials.at(1).baseColorPixels == std::vector<std::uint8_t>(16, 255),
          "Fallback pixel provenance");
    bool rejected = false;
    try {
        (void)loadEmbeddedGltfMaterials(document, false, {nlohmann::json::object()});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "Image settings must match the image table");
    check(loadEmbeddedGltfMaterials(R"({"asset":{"version":"2.0"}})").empty(), "Empty material table");
    std::cout << "material=" << m.name << " coverage=" << m.alphaCutoff
              << " class=" << assetMaterialClassName(m.materialClass) << " rgba=";
    for (const auto byte : m.baseColorPixels) std::cout << static_cast<unsigned>(byte) << ',';
    std::cout << " roughness=" << static_cast<unsigned>(m.metallicRoughnessPixels.at(1))
              << " metallic=" << static_cast<unsigned>(m.metallicRoughnessPixels.at(2)) << '\n';
}
} // namespace

int main() {
    try { checkMaterials(); }
    catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

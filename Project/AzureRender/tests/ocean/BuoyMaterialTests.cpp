#include "assets/GltfLoader.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/TextureImportSettings.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) try {
    using namespace azurerender;
    if (argc != 2) throw std::invalid_argument("Expected the production buoy mesh");
    bool embedded = false;
    const auto model = loadGltfAsset(argv[1], embedded);
    if (!embedded || model.vertices.empty() || model.primitives.empty())
        throw std::runtime_error("Missing geometry or external texture dependency");
    const auto& material = model.materials.at(0);
    if (!material.normalTexturePresent || material.normalWidth != 2048 || material.normalHeight != 2048 ||
        material.normalPixels.size() != 2048 * 2048 * 4 ||
        material.textureSettings[1].colorSpace != "linear" ||
        material.textureSettings[1].semantic() != TextureFilterSemantic::Normal ||
        packMaterialSurfaceProfile(material).rows[22][0] != 0.F)
        throw std::runtime_error("The imported tangent normal atlas must reach the material table");
    std::size_t detailed = 0;
    for (std::size_t i = 0; i < material.normalPixels.size(); i += 4) {
        const auto& pixels = material.normalPixels;
        if (std::abs(pixels[i] - 128) + std::abs(pixels[i + 1] - 128) > 3) ++detailed;
    }
    if (detailed < 2048 * 2048 / 100) throw std::runtime_error("Flat buoy normal map");
    for (const auto& vertex : model.vertices) {
        const auto& n = vertex.normal;
        const auto& t = vertex.tangent;
        const auto cosine = n[0]*t[0] + n[1]*t[1] + n[2]*t[2];
        if (!(std::abs(cosine) < .01F && std::abs(t[3]) == 1.F &&
              std::abs(t[0]*t[0] + t[1]*t[1] + t[2]*t[2] - 1.F) < .01F))
            throw std::runtime_error("Invalid tangent frame on the buoy");
    }
    std::cout << "Buoy normal texels with relief: " << detailed << ", vertices: " << model.vertices.size() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

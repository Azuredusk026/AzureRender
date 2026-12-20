#include "render/scene_passes/SceneMaterialFrame.hpp"
#include "support/Check.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>

using namespace azurerender;

namespace {
std::uint32_t bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

// The shader consumes 32 words. Keep the expected values independent of C++ field offsets.
void verifyLayout() {
    AssetMaterial source;
    source.alphaCutoff = 0.25F;
    source.alphaMode = AssetAlphaMode::Mask;
    source.emissiveStrength = 2.F;
    source.showcasePlatform = 3.F;
    source.aoColor = {4, 5, 6, 7};
    source.lamShadowColor = {8, 9, 10, 11};
    source.matcapColor = {12, 13, 14, 15};
    source.hairViewParameters = {-12, -13, -14, -15};
    source.hairParameters = {16, 17, 18, 19};
    source.styleParameters = {20, 21, 22, 23};
    source.featureParameters = {24, 25, 26, 27};
    source.materialClass = AssetMaterialClass::Hair;
    source.materialFeatures = MaterialFeatureHairAnisotropy;
    source.materialProfileVersion = 2;

    std::array<std::uint32_t, 32> expected{bits(0.25F), 1};
    for (std::size_t i = 2; i < 28; ++i) {
        const auto value = static_cast<float>(i);
        expected[i] = bits(i >= 12 && i < 16 ? -value : value);
    }
    expected[28] = 3;
    expected[29] = 2;
    expected[30] = 2;
    expected[31] = 74;
    const MaterialPushConstants shadow(source, 37);
    AZURE_TEST_CHECK(std::memcmp(&shadow, expected.data(), sizeof(expected)) == 0);

    const SceneMaterialFrame frame{true, true};
    auto main = frame.push(source, 37);
    expected[29] |= 0xc0000000U;
    AZURE_TEST_CHECK(std::memcmp(&main, expected.data(), sizeof(expected)) == 0);
    main.select();
    main.select();
    expected[31] |= 1;
    AZURE_TEST_CHECK(std::memcmp(&main, expected.data(), sizeof(expected)) == 0);

    source.materialClass = AssetMaterialClass::Generic;
    source.alphaMode = AssetAlphaMode::Blend;
    const auto glass = frame.push(source, 0);
    AZURE_TEST_CHECK(glass.matcapColor == source.matcapColor);
    AZURE_TEST_CHECK(glass.materialFeatures == 0x40000002U);
    AZURE_TEST_CHECK(glass.indexAndSelection == 0);
    AZURE_TEST_CHECK(glass.alphaCutoff == source.alphaCutoff);
    source.materialClass = AssetMaterialClass::Overlay;
    AZURE_TEST_CHECK(frame.push(source, 0).materialFeatures == 2);
    AZURE_TEST_CHECK(source.materialFeatures == 2);
}
} // namespace

int main() {
    try {
        verifyLayout();
        std::cout << "Scene material layout, authored and frame features, selection and coverage passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

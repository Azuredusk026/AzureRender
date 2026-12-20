#include "app/HudGeometry.hpp"
#include "app/TechnicalSequence.hpp"
#include "support/Check.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace {
using namespace azurerender;

void checkSequence() {
    const TechnicalSequence sequence(900, 60);
    AZURE_TEST_CHECK(sequence.chapterFrames == 180);
    AZURE_TEST_CHECK(sequence.fadeFrames == 21);
    AZURE_TEST_CHECK(sequence.titleFrames == 120);
    AZURE_TEST_CHECK(sequence.at(0).fade == 1 && sequence.at(0).titleOpacity == 0);
    AZURE_TEST_CHECK(sequence.at(15).titleOpacity == 1);
    AZURE_TEST_CHECK(sequence.at(21).fade == 0);
    AZURE_TEST_CHECK(sequence.at(119).showTitle && sequence.at(119).titleOpacity > 0);
    AZURE_TEST_CHECK(!sequence.at(120).showTitle);
    AZURE_TEST_CHECK(sequence.at(179).fade == 1);
    AZURE_TEST_CHECK(!sequence.at(740).showPanel && sequence.at(741).showPanel);
    AZURE_TEST_CHECK(sequence.at(899).fade == 1 && sequence.at(899).showPanel);
    const std::uint32_t views[] = {0, 1, 2, 3, 0};
    const char* names[] = {"beauty", "world-normal", "internal-outline", "shadow-map", "beauty-hud"};
    for (std::uint32_t i = 0; i < 5; ++i) {
        const auto first = sequence.at(i * 180);
        AZURE_TEST_CHECK(first.index == i && first.chapter().view == views[i]);
        AZURE_TEST_CHECK(std::strcmp(first.chapter().key, names[i]) == 0);
        AZURE_TEST_CHECK(sequence.at(i * 180 + 179).index == i);
    }
    const TechnicalSequence shortClip(5, 1);
    AZURE_TEST_CHECK(shortClip.fadeFrames == 0 && shortClip.titleFrames == 1);
    AZURE_TEST_CHECK(shortClip.at(4).showPanel && shortClip.at(4).fade == 0);
    for (unsigned count : {0U, 4U, 6U}) {
        bool rejected = false;
        try {
            (void)TechnicalSequence(count, 60);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        AZURE_TEST_CHECK(rejected);
    }
}

void checkGeometry() {
    HudGeometry hud;
    bool rejected = false;
    try {
        (void)hud.build(0, 720, {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    HudContent stats;
    stats.panel = "AZURERENDER VULKAN RENDERER\nGPU  : ORBIT TEST 123\nFRAME: 1280X720  VIEW: WORLD NORMAL\n"
                  "STYLE: ON  OUTLINE: ON\nGPU MS: WARMING UP";
    const auto first = hud.build(1280, 720, stats);
    const auto& second = hud.build(1280, 720, stats);
    AZURE_TEST_CHECK(!first.empty() && first.size() == second.size());
    AZURE_TEST_CHECK(std::memcmp(first.data(), second.data(), first.size() * sizeof(HudVertex)) == 0);
    AZURE_TEST_CHECK(first.size() % 6 == 0 && first.size() > 12);
    const auto* storage = second.data();

    HudContent shade;
    shade.fade = 1;
    const auto& quad = hud.build(1280, 720, shade);
    AZURE_TEST_CHECK(quad.size() == 6 && quad.data() == storage);
    AZURE_TEST_CHECK(quad[0].position[0] == -1 && quad[0].position[1] == -1);
    AZURE_TEST_CHECK(quad[2].position[0] == 1 && quad[2].position[1] == 1);
    AZURE_TEST_CHECK(quad[5].color[3] == 255);

    shade.title = "WORLD NORMAL";
    shade.subtitle = "GEOMETRIC NORMAL ATTACHMENT";
    shade.titleOpacity = .5F;
    shade.panel = std::string(5000, 'M');
    const auto& dense = hud.build(1920, 1080, shade);
    AZURE_TEST_CHECK(dense.size() <= HudGeometry::kMaxVertices && dense.size() % 6 == 0);
    AZURE_TEST_CHECK(dense.size() > 6 && dense[6].color[3] == 127);
    AZURE_TEST_CHECK(std::all_of(dense.begin(), dense.end(), [](const auto& vertex) {
        return std::isfinite(vertex.position[0]) && std::isfinite(vertex.position[1]);
    }));
    AZURE_TEST_CHECK(hud.build(1280, 720, {}).empty());
    stats.panel = "LABEL\x01\t\nVALUE";
    const auto safe = hud.build(1280, 720, stats);
    stats.panel = "LABEL??\nVALUE";
    const auto& ascii = hud.build(1280, 720, stats);
    AZURE_TEST_CHECK(safe.size() == ascii.size());
    AZURE_TEST_CHECK(std::memcmp(safe.data(), ascii.data(), safe.size() * sizeof(HudVertex)) == 0);
}

} // namespace

int main() try {
    checkSequence();
    checkGeometry();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

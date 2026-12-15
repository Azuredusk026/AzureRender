#include "render/CascadedShadow.hpp"
#include "render/MainLightShadowSettings.hpp"
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
void require(bool condition) {
    if (!condition) throw std::runtime_error("Main light shadow contract failed");
}

void checkLevel(unsigned level, unsigned atlas, unsigned configured, unsigned active, unsigned tile) {
    SettingRegistry registry;
    registerMainLightShadowQuality(registry);
    require(mainLightShadowLayout(registry).quality == 2);
    require(registry.set(MainLightShadowLayout::key, level, SettingSource::CommandLine).passed);
    registry.applyPending();
    registry.start();
    const auto layout = mainLightShadowLayout(registry);
    require(layout.quality == level && layout.atlasSize == atlas && layout.tileSize() == tile);
    require(layout.activeCascades() == active && layout.configuredCascades == configured);
    require(layout.storageSize() == (active ? atlas : 16U) && layout.storageSize() % 8 == 0);
    require(!registry.set(MainLightShadowLayout::key, 0, SettingSource::Console).passed);
    require(mainLightShadowLayout(registry).quality == level);
    const auto report = mainLightShadowReport(layout);
    require(report.at("enabled") == (active != 0) && report.at("quality") == level);
    require(report.at("atlasSize") == atlas && report.at("tileSize") == tile);
    require(report.at("storageSize") == layout.storageSize());
    require(report.at("configuredCascades") == configured && report.at("activeCascades") == active);
    if (active) {
        const auto splits = computeCascadeSplits(0.1F, 100.0F, active, 0.65F);
        require(splits.size() == active && std::abs(splits.back() - 100.0F) < 0.001F);
        for (unsigned i = 0; i < active; ++i) {
            require(i == 0 || splits[i] > splits[i - 1]);
            require((i % 2 + 1) * tile <= atlas && (i / 2 + 1) * tile <= atlas);
        }
    }
    std::cout << report.dump() << '\n';
}
} // namespace

int main() {
    checkLevel(0, 0, 1, 0, 0);
    checkLevel(1, 2048, 2, 2, 1024);
    checkLevel(2, 4096, 4, 4, 2048);
    azurerender::SettingRegistry settings;
    azurerender::registerMainLightShadowQuality(settings);
    for (const auto& value : std::array<nlohmann::json, 5>{-1, 3, 1.5, true, "high"})
        require(!settings.set(azurerender::MainLightShadowLayout::key, value,
                              azurerender::SettingSource::CommandLine).passed);
    try {
        (void)azurerender::MainLightShadowLayout::resolve(3);
    } catch (const std::invalid_argument&) {
        return 0;
    }
    return 1;
}

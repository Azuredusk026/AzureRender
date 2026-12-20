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

void checkFilters() {
    constexpr const char* names[]{"contact-hardening", "nearest", "bilinear", "tent-3", "tent-5", "tent-7"};
    constexpr unsigned comparisons[]{0, 1, 4, 16, 36, 64};
    for (unsigned level = 0; level < 3; ++level) {
        for (unsigned kernel = 0; kernel < 6; ++kernel) {
            SettingRegistry registry;
            registerMainLightShadowQuality(registry);
            require(mainLightShadowLayout(registry).filter == MainLightShadowFilter::ContactHardening);
            require(registry.set(MainLightShadowLayout::key, level, SettingSource::CommandLine).passed);
            require(registry.set(MainLightShadowLayout::filterKey, kernel, SettingSource::CommandLine).passed);
            registry.applyPending();
            registry.start();
            const auto layout = mainLightShadowLayout(registry);
            require(mainLightShadowReport(layout) == mainLightShadowReport(MainLightShadowLayout::resolve(level)));
            require(mainShadowNeedsTileBounds(layout.filter) == (kernel == 0));
            const auto filter = mainLightShadowFilterReport(layout);
            require(filter.at("requested") == kernel && filter.at("mode") == (level ? names[kernel] : "disabled"));
            if (!level || kernel) require(filter.at("fixedComparisonsPerCascade") == (level ? comparisons[kernel] : 0u));
            else require(filter.at("fixedComparisonsPerCascade").is_null());
            for (float radius : {1.0F, 7.25F, 16.0F}) {
                const auto packed = mainShadowKernelParameter(layout.filter, radius);
                require(packed == (kernel ? -static_cast<float>(kernel) : radius));
            }
            require(!registry.set(MainLightShadowLayout::filterKey, (kernel + 1) % 6, SettingSource::Console).passed);
            require(mainLightShadowLayout(registry).filter == layout.filter);
        }
    }
    SettingRegistry settings;
    registerMainLightShadowQuality(settings);
    for (const auto& value : std::array<nlohmann::json, 6>{-1, 6, 2.5, true, "tent-3", nullptr})
        require(!settings.set(MainLightShadowLayout::filterKey, value, SettingSource::CommandLine).passed);
    try {
        (void)MainLightShadowLayout::resolve(2, 6);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Invalid kernel accepted");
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
    checkFilters();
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

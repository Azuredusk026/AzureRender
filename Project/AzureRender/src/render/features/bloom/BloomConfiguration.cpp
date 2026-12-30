#include "render/features/bloom/BloomConfiguration.hpp"
#include "render/features/bloom/BloomSettings.hpp"
#include "foundation/SettingRegistry.hpp"

#include <ostream>

namespace azurerender {
namespace {
constexpr VkDeviceSize mib = 1024ULL * 1024;
}

void BloomConfiguration::registerSettings(SettingRegistry& r) {
    r.add({"render.bloomPyramidLevels", "HDR bloom levels, zero selects the local filter",
           0, 0., 6., false, true, true});
    r.add({"render.bloomWide", "Preserve hue and distribute bloom across the entire pyramid",
           false, {}, {}, false, true, true});
    r.add({"render.bloomBudgetMiB", "Maximum bloom image bytes in MiB across the view",
           128, 1., 512., false, true, true});
    r.add({"render.bloomSpread", "Fraction of bloom energy retained by the next coarser level",
           0.6, 0., 1., false, true, true});
    r.add({"render.bloomReconstruction", "Bloom reconstruction (0 normalized, 1 progressive 2x, 2 progressive 4x)",
           0, 0., 2., false, true, true});
    r.add({"render.bloomResolution", "Progressive reference width blend in tenths",
           1, 1., 10., false, true, true});
}

BloomConfiguration BloomConfiguration::read(const SettingRegistry& r) {
    return {r.get("render.bloomPyramidLevels").get<unsigned>(),
            r.get("render.bloomBudgetMiB").get<unsigned>() * mib,
            r.get("render.bloomSpread").get<float>(), r.get("render.bloomWide").get<bool>(),
            static_cast<BloomReconstruction>(r.get("render.bloomReconstruction").get<unsigned>()),
            r.get("render.bloomResolution").get<unsigned>()};
}

nlohmann::json BloomStatus::report(const BloomSettings& bloom) const {
    return {{"requestedLevels", requested.levels}, {"availableLevels", availableLevels},
            {"appliedLevels", appliedLevels}, {"fallback", fallback}, {"wide", wide},
            {"reconstruction", static_cast<unsigned>(requested.reconstruction)},
            {"resolution", requested.resolution}, {"spread", bloom.scatter.value_or(scatter())},
            {"softKnee", bloom.softKnee}, {"threshold", bloom.threshold}, {"budgetMiB", requested.budget / mib},
            {"baseWidth", base.width}, {"baseHeight", base.height},
            {"storageBytes", bytes}, {"allocatedBytes", allocated}};
}

void BloomStatus::appendCaptureKey(std::ostream& output, const BloomSettings& bloom) const {
    if (bloom.softKnee != 0.F || bloom.scatter)
        output << "|bloomShape|" << bloom.softKnee << '|' << bloom.scatter.value_or(-1.F);
    if (wide) output << "|wideBloom|" << appliedLevels;
    if (requested.reconstruction != BloomReconstruction::Normalized && appliedLevels)
        output << "|progressiveBloom|" << static_cast<unsigned>(requested.reconstruction) << '|'
               << requested.resolution << '|' << appliedLevels << '|' << bloom.scatter.value_or(scatter());
}

void BloomStatus::writeCapture(std::ostream& output, const BloomSettings& bloom) const {
    output
        << "  \"bloomSettings\": {\n"
        << "    \"schemaVersion\": "
        << BloomSettings::kSchemaVersion << ",\n"
        << "    \"enabled\": "
        << (bloom.enabled ? "true" : "false") << ",\n"
        << "    \"threshold\": " << bloom.threshold << ",\n"
        << "    \"strength\": " << bloom.strength << ",\n"
        << "    \"softKnee\": " << bloom.softKnee << ",\n"
        << "    \"wide\": " << (wide ? "true" : "false") << ",\n"
        << "    \"levels\": " << appliedLevels << ",\n";
    if (requested.reconstruction != BloomReconstruction::Normalized)
        output << "    \"reconstruction\": " << static_cast<unsigned>(requested.reconstruction) << ",\n"
               << "    \"resolution\": " << requested.resolution << ",\n";
    output
        << "    \"scatter\": " << bloom.scatter.value_or(scatter()) << "\n"
        << "  },\n";
}
} // namespace azurerender

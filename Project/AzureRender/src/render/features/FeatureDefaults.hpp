#pragma once
#include "render/features/bloom/BloomSettings.hpp"
#include "render/features/color_grading/ColorGradingSettings.hpp"
#include "render/features/face_sdf/FaceSdfSettings.hpp"
#include "render/features/layered2d/Layered2DSettings.hpp"
#include "render/features/lens/ScreenLensSettings.hpp"

namespace azurerender {
// Inline projections for the fields of the v20 level document. These
// remain editable by existing scene tools. Per-view extensions live
// exclusively in FeatureSettingsBag and do not enlarge this record.
struct FeatureDefaults {
    using Layered = Layered2DSettings;
    bool faceSdfFeature = true;
    FaceSdfSettings faceSdf;
    BloomSettings bloom;
    GradeSettings grade;
    ScreenLensSettings lens;
    Layered2DSettings layered;

    void validateFeatures() const {
        faceSdf.validate();
        bloom.validate();
        grade.validate();
        lens.validate();
        layered.validate();
    }
    void migrateFeatures(std::uint32_t version) { grade.migrate(version); }
};
} // namespace azurerender

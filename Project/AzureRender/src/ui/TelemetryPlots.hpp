#pragma once

#include "NodeGraphCanvas.hpp"

namespace azurerender::ui {

// Durations in milliseconds, oldest first. A missing sample produces a gap.
void telemetryPlot(const char* label, const std::vector<float>& values,
                   GraphTone tone = GraphTone::Accent, float height = 0);
void telemetryBar(const char* label, float value, float total, GraphTone tone = GraphTone::Accent);

} // namespace azurerender::ui

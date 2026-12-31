#pragma once

#include <array>

namespace azurerender {

// The indices address the screen composite, independently of scene-local views.
struct DisplayDiagnostic {
    const char* key;
    const char* name;
    const char* hud;
};

inline constexpr std::array<DisplayDiagnostic, 5> kDisplayDiagnostics{{
    {"beauty", "Beauty", "BEAUTY"},
    {"world-normal", "World Normal", "WORLD NORMAL"},
    {"internal-outline", "Internal Outline", "INTERNAL OUTLINE"},
    {"shadow-map", "Shadow Map", "SHADOW MAP"},
    {"depth", "Depth", "DEPTH"},
}};

} // namespace azurerender

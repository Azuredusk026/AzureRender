#pragma once
#include <string_view>

namespace azurerender {

// Preparing CPU inputs and recording secondary command buffers have independent
// lifetimes. This switch only exposes the host's existing pool to preparation.
constexpr bool parallelScenePreparation(bool serialRecording, const char* optIn) noexcept {
    return !serialRecording || (optIn && std::string_view(optIn)=="1");
}

} // namespace azurerender

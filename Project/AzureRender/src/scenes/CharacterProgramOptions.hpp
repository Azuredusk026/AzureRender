#pragma once

namespace azurerender {
#if defined(AZURE_SURFACE_RADIANCE_DIAGNOSTICS)
inline constexpr bool kSurfaceRadianceDiagnostics = true;
#else
inline constexpr bool kSurfaceRadianceDiagnostics = false;
#endif
#if defined(AZURE_SURFACE_RADIANCE_FRAME_SELECTION)
inline constexpr bool kSurfaceRadianceFrameSelection = true;
#else
inline constexpr bool kSurfaceRadianceFrameSelection = false;
#endif

} // namespace azurerender

#pragma once

#include "app/capture/CaptureManifest.hpp"
#include "app/capture/CaptureMaterials.hpp"
#include <nlohmann/json.hpp>
#include <iosfwd>

namespace azurerender::capture {

struct CaptureState {
    std::string rampProfileHash, rampAtlasHash, lutHash, cascadeFractions, fingerprint;
    float nearPlane{}, farPlane{};
    nlohmann::json lens, cameraUp;
    CaptureMaterials materials;
    bool filterAfterResolve = false;

    static CaptureState resolve(const CaptureSession&, const CaptureView&);
};

void appendCaptureAttachments(std::ostream&, const std::filesystem::path& directory,
                              const ISceneRenderer* scene);

} // namespace azurerender::capture

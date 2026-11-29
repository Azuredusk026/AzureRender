#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace azurerender::atmosphere {

using Rgb = std::array<double, 3>;

// All distances are metres and optical coefficients are per metre.
struct Medium {
    double groundRadius = 6360000;
    double atmosphereHeight = 60000;
    double rayleighHeight = 8000;
    double mieHeight = 1200;
    Rgb rayleigh{5.802e-6, 13.558e-6, 33.1e-6};
    double mieScattering = 3.996e-6;
    double mieExtinction = 4.44e-6;

    double rayleighMaximumAltitude=1e9, mieMaximumAltitude=1e9;
    void validate() const;
};

struct RadialRay {
    double altitude;
    double zenithCosine;
};

struct OpticalPath {
    double distance;
    bool ground;
};

struct OpticalReference {
    double distance;
    bool ground;
    Rgb opticalDepth;
    Rgb transmission;
};

struct TransmittanceLut {
    Medium medium;
    std::uint32_t width;
    std::uint32_t height;
    // Row zero is ground. Endpoint samples occupy the first and last texel centers.
    std::vector<std::array<float, 4>> texels;
};

[[nodiscard]] OpticalPath opticalPath(const Medium&, RadialRay);
[[nodiscard]] OpticalReference referenceTransmittance(const Medium&, RadialRay);
[[nodiscard]] std::array<double, 2> transmittanceCoordinates(const Medium&, RadialRay);
[[nodiscard]] RadialRay transmittanceRay(const Medium&, double u, double v);
[[nodiscard]] TransmittanceLut generateTransmittanceLut(const Medium&, std::uint32_t width = 256,
                                                       std::uint32_t height = 64);
[[nodiscard]] Rgb sampleToSpace(const TransmittanceLut&, RadialRay);

}  // namespace azurerender::atmosphere

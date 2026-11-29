#include "Transmittance.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace azurerender::atmosphere;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void near(double actual, double expected, double tolerance, const char* message) {
    require(std::isfinite(actual) && std::abs(actual - expected) <= tolerance, message);
}
}

int main() try {
    Medium medium;
    const double height = medium.atmosphereHeight;
    const auto vertical = referenceTransmittance(medium, {0, 1});
    require(!vertical.ground && vertical.distance == height, "Vertical path ends at the atmosphere top");
    const auto densityColumn = [height](double scale) { return -scale * std::expm1(-height / scale); };
    for (std::size_t channel = 0; channel < 3; ++channel) {
        const double expected = medium.rayleigh[channel] * densityColumn(medium.rayleighHeight)
            + medium.mieExtinction * densityColumn(medium.mieHeight);
        near(vertical.opticalDepth[channel], expected, 1e-9, "Vertical optical depth has a closed form");
        near(vertical.transmission[channel], std::exp(-expected), 1e-9, "Beer–Lambert law");
    }

    const auto tangent = referenceTransmittance(medium, {0, 0});
    require(!tangent.ground && tangent.distance > vertical.distance, "A ground tangent reaches the atmosphere top");
    require(tangent.opticalDepth[0] > vertical.opticalDepth[0], "Horizon traverses a thicker column");
    const auto down = referenceTransmittance(medium, {2000, -1});
    require(down.ground && down.distance == 2000, "Downward ray hits ground at its starting altitude");

    auto vacuum = medium;
    vacuum.rayleigh.fill(0);
    vacuum.mieExtinction = vacuum.mieScattering = 0;
    const auto vacuumTable = generateTransmittanceLut(vacuum);
    require(sampleToSpace(vacuumTable, {300, .2}) == Rgb{1, 1, 1}, "Vacuum transmits all visible light");
    require(sampleToSpace(vacuumTable, {300, -1}) == Rgb{}, "Planet still occludes the sun in a vacuum");

    const auto table = generateTransmittanceLut(medium);
    require(table.texels.size() == table.width * table.height, "The texture dimensions match its storage");
    double maximumError = 0;
    unsigned queries = 0;
    for (unsigned i = 0; i < 27; ++i) {
        for (unsigned j = 0; j < 31; ++j) {
            const auto ray = transmittanceRay(medium, (i + .31) / 27, (j + .47) / 31);
            const auto uv = transmittanceCoordinates(medium, ray);
            near(uv[0], (i + .31) / 27, 1e-11, "Distance coordinate roundtrips");
            near(uv[1], (j + .47) / 31, 1e-11, "Altitude coordinate roundtrips");
            const auto exact = referenceTransmittance(medium, ray).transmission;
            const auto actual = sampleToSpace(table, ray);
            for (std::size_t channel = 0; channel < 3; ++channel) {
                require(actual[channel] >= 0 && actual[channel] <= 1, "Transmittance is finite and bounded");
                maximumError = std::max(maximumError, std::abs(actual[channel] - exact[channel]));
            }
            ++queries;
        }
    }
    require(maximumError <= .0025, "Bilinear LUT exceeds the maximum absolute error budget");
    near(sampleToSpace(table, {height, 1})[0], 1, 1e-12, "Outward ray at the top is identity");
    require(sampleToSpace(table, {height, -1}) == Rgb{}, "Sun below the planet remains blocked at the top");
    const auto grazing = sampleToSpace(table, {0, 0});
    const auto justAbove = sampleToSpace(table, {0, 1e-6});
    near(grazing[0], justAbove[0], 1e-5, "Unoccluded side of the horizon is continuous");

    bool invalid = false;
    try { (void)referenceTransmittance(medium, {0, std::numeric_limits<double>::quiet_NaN()}); }
    catch (const std::invalid_argument&) { invalid = true; }
    require(invalid, "Nonfinite directions are rejected");
    invalid = false;
    try { (void)generateTransmittanceLut(medium, 1, 32); }
    catch (const std::invalid_argument&) { invalid = true; }
    require(invalid, "A texture axis needs two endpoints");
    std::cout << queries << " LUT queries, maximum absolute error " << maximumError << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

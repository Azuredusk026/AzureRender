#pragma once

#include <array>
#include <limits>
#include <vector>

namespace azurerender::clouds {
using Vector3 = std::array<float,3>;

struct Bounds {
    Vector3 minimum;
    Vector3 maximum;
};

class DensityGrid {
public:
    // The x index varies fastest. Lattice endpoints map to normalized coordinates zero and one.
    DensityGrid(std::array<unsigned,3> dimensions, std::vector<float> density);
    [[nodiscard]] float sample(Vector3 coordinate) const noexcept;

private:
    std::array<unsigned,3> dimensions_;
    std::vector<float> density_;
};

struct Ray {
    Vector3 origin;
    Vector3 direction;
    // Opaque view distance in metres. Positive infinity denotes unobstructed sky.
    float sceneDistance = std::numeric_limits<float>::infinity();
};

struct MarchSettings {
    float extinction = .001F;  // Inverse metres at unit density.
    float stepLength = 50;     // Metres.
    unsigned maxSteps = 128;
    Vector3 sourceRadiance{};  // Linear RGB per optical-depth contribution.
};

struct Transport {
    Vector3 radiance{};
    float transmittance = 1;
};

[[nodiscard]] Transport march(const DensityGrid& density, const Bounds& bounds,
                              const Ray& ray, const MarchSettings& settings);
}

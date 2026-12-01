#include "runtime/EnvironmentComponents.hpp"

int main() {
    const azurerender::AtmosphereComponent value;
    const azurerender::OceanSurfaceComponent ocean;
    const azurerender::VolumetricCloudComponent clouds;
    return value.enabled || value.planetRadiusMeters != 6360000.F || value.sunDirection[1] != 1.F
        || value.sunDiskRadiusDegrees != .31225355F || ocean.surfaceRoughness != .14F
        || ocean.skyReflectionStrength != 1.F || clouds.shapeScale != 1.F;
}

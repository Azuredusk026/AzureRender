#include "runtime/EnvironmentComponents.hpp"

int main() {
    const azurerender::AtmosphereComponent value;
    return value.enabled || value.planetRadiusMeters != 6360000.F || value.sunDirection[1] != 1.F;
}

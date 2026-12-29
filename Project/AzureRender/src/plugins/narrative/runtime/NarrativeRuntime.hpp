#pragma once

#include "PresentationBindings.hpp"

namespace azurerender {
class SystemRegistry;
namespace narrative {
// Composition roots choose factories. Projects can only select registered names.
void registerRuntime(SystemRegistry&, PresentationBindings bindings = standardPresentation());
}
} // namespace azurerender

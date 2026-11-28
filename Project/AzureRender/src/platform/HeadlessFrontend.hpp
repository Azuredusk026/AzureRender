#pragma once

#include "platform/HostFrontend.hpp"

namespace azurerender {

std::unique_ptr<HostFrontend> makeHeadlessHostFrontend(const HostFrontendConfig& config);

} // namespace azurerender

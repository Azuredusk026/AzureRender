#pragma once

#include <functional>

namespace azurerender {
enum class AssetDomain { Model, Image, Audio };
using AssetCancellation = std::function<bool()>;
}

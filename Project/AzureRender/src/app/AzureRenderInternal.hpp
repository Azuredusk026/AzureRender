#pragma once
#include "render/RenderMath.hpp"

#include <string>

namespace azurerender::internal {
inline std::string printableHudText(std::string value, const std::size_t limit) {
    for (char &character : value) {
        const unsigned char code = static_cast<unsigned char>(character);
        if (code < 32 || code > 126) {
            character = '?';
        }
    }
    if (value.size() > limit) {
        value.resize(limit);
    }
    return value;
}
} // namespace azurerender::internal

#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace azurerender {
class EditorContext;

// One JSON sidecar under config/. A missing file is distinct from an empty file.
struct WorkbenchPresetFiles {
    using Bytes = std::optional<std::string>;
    static constexpr std::size_t maxBytes = 256 * 1024;
    static Bytes read(const EditorContext&, const std::string& basename);
    static void replace(const EditorContext&, const std::string& basename,
                        const Bytes& expected, const Bytes& desired);
};
}  // namespace azurerender

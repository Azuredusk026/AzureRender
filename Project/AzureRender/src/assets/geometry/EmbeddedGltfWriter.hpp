#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace azurerender::geometry {

// Owns the JSON document and the aligned binary payload of a single glTF file.
class EmbeddedGltfWriter {
public:
    explicit EmbeddedGltfWriter(const std::string& generator);

    nlohmann::json data;
    std::vector<unsigned char> bytes;

    std::size_t accessor(const std::vector<float>& input, std::size_t stride,
                         const std::string& type, bool bounds = false);
    std::size_t indices(const std::vector<std::uint32_t>& input);
    std::size_t joints(const std::vector<std::uint16_t>& input);
    std::string finish();
};

} // namespace azurerender::geometry

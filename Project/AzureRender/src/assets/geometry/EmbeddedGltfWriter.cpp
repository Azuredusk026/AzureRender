#include "EmbeddedGltfWriter.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace azurerender::geometry {
using Json = nlohmann::json;

EmbeddedGltfWriter::EmbeddedGltfWriter(const std::string& generator)
    : data{{"asset", {{"version", "2.0"}, {"generator", generator}}},
           {"scene", 0},
           {"scenes", Json::array()},
           {"nodes", Json::array()},
           {"meshes", Json::array()},
           {"materials", Json::array()},
           {"accessors", Json::array()},
           {"bufferViews", Json::array()}} {}

namespace {
std::string base64(const std::vector<unsigned char>& bytes) {
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned n = (static_cast<unsigned>(bytes[i]) << 16) |
                           (i + 1 < bytes.size() ? static_cast<unsigned>(bytes[i + 1]) << 8 : 0) |
                           (i + 2 < bytes.size() ? bytes[i + 2] : 0);
        out += alphabet[(n >> 18) & 63];
        out += alphabet[(n >> 12) & 63];
        out += i + 1 < bytes.size() ? alphabet[(n >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? alphabet[n & 63] : '=';
    }
    return out;
}
template <class T>
std::size_t buffer(EmbeddedGltfWriter& writer, const std::vector<T>& input, std::size_t stride,
                   const std::string& type, unsigned componentType) {
    if (!stride || input.empty() || input.size() % stride)
        throw std::invalid_argument("Generated accessor requires complete elements");
    while (writer.bytes.size() % 4)
        writer.bytes.push_back(0);
    const auto offset = writer.bytes.size(), size = input.size() * sizeof(T);
    if (offset + size > 96 * 1024 * 1024)
        throw std::invalid_argument("Generated embedded buffer budget exceeded");
    const auto* bytes = reinterpret_cast<const unsigned char*>(input.data());
    writer.bytes.insert(writer.bytes.end(), bytes, bytes + size);
    writer.data["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", size}});
    const auto index = writer.data["accessors"].size();
    writer.data["accessors"].push_back({{"bufferView", writer.data["bufferViews"].size() - 1},
                                        {"componentType", componentType},
                                        {"count", input.size() / stride},
                                        {"type", type}});
    return index;
}
} // namespace
std::size_t EmbeddedGltfWriter::accessor(const std::vector<float>& input, std::size_t stride,
                                         const std::string& type, bool bounds) {
    for (const auto n : input)
        if (!std::isfinite(n))
            throw std::invalid_argument("Generated accessor contains non-finite values");
    const auto index = buffer(*this, input, stride, type, 5126);
    if (bounds) {
        std::vector<float> lo(stride, std::numeric_limits<float>::max()),
            hi(stride, std::numeric_limits<float>::lowest());
        for (std::size_t i = 0; i < input.size(); ++i) {
            lo[i % stride] = std::min(lo[i % stride], input[i]);
            hi[i % stride] = std::max(hi[i % stride], input[i]);
        }
        data["accessors"][index]["min"] = lo;
        data["accessors"][index]["max"] = hi;
    }
    return index;
}
std::size_t EmbeddedGltfWriter::indices(const std::vector<std::uint32_t>& input) {
    return buffer(*this, input, 1, "SCALAR", 5125);
}
std::size_t EmbeddedGltfWriter::joints(const std::vector<std::uint16_t>& input) {
    return buffer(*this, input, 4, "VEC4", 5123);
}
std::string EmbeddedGltfWriter::finish() {
    data["buffers"] = Json::array({{{"byteLength", bytes.size()},
                                    {"uri", "data:application/octet-stream;base64," + base64(bytes)}}});
    auto result = data.dump();
    if (result.size() > 128 * 1024 * 1024)
        throw std::invalid_argument("Generated glTF exceeds output byte budget");
    return result;
}
} // namespace azurerender::geometry

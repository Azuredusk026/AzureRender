#include "runtime/StudioLightLibrary.hpp"

#include "resources/ResourceLocator.hpp"
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

namespace azurerender {
namespace {
std::string text(const nlohmann::json& item, const char* key) {
    auto value = item.at(key).get<std::string>();
    if (value.empty() || value.size() > 256 || value.find('\0') != std::string::npos)
        throw std::invalid_argument(std::string("Invalid studio light ") + key);
    return value;
}
} // namespace

StudioLightLibrary::StudioLightLibrary(const std::filesystem::path& catalog) {
    std::ifstream stream(catalog);
    if (!stream) throw std::runtime_error("Cannot read studio lights: " + catalog.u8string());
    const auto data = nlohmann::json::parse(stream);
    const auto& worlds = data.at("worlds");
    if (!data.at("schemaVersion").is_number_integer() || data.at("schemaVersion") != 1 ||
        !worlds.is_array() || worlds.empty() || worlds.size() > 256)
        throw std::invalid_argument("Invalid studio light catalog");
    std::set<std::string> ids;
    for (const auto& item : worlds) {
        const auto id = text(item, "id");
        const auto image = text(item, "image");
        if (id.size() > 120 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos ||
            !ids.insert(id).second || image.find_first_of("/\\:") != std::string::npos ||
            image == "." || image == "..")
            throw std::invalid_argument("Invalid or duplicate studio light: " + id);

        StudioLight light;
        light.id = id;
        light.group = text(item, "group");
        light.title = text(item, "title");
        light.english = text(item, "english");
        light.name = text(item, "name");
        light.author = text(item, "author");
        light.url = text(item, "url");
        light.license = text(item, "license");
        const auto ext = std::filesystem::u8path(image).extension();
        if (ext != ".exr" && ext != ".jpg")
            throw std::invalid_argument("Unsupported studio light image: " + id);
        light.hdr = ext == ".exr";
        light.width = item.at("width").get<unsigned>();
        light.bytes = item.at("bytes").get<std::uintmax_t>();
        light.previewPath = catalog.parent_path() / "previews" / (id + ".exr");
        auto binding = std::make_shared<WorldRadiance>();
        binding->path = (catalog.parent_path() / std::filesystem::u8path(image)).u8string();
        binding->fingerprint = text(item, "sha256");
        const auto& terms = item.at("diffuse");
        if (light.width < 1024 || light.width > 8192 || !light.bytes || light.bytes > 64U * 1024 * 1024 ||
            !terms.is_array() || terms.size() != binding->diffuse.size() || binding->fingerprint.size() != 64 ||
            binding->fingerprint.find_first_not_of("abcdef0123456789") != std::string::npos)
            throw std::invalid_argument("Malformed studio light metadata: " + id);
        for (unsigned i = 0; i < terms.size(); ++i) {
            if (!terms[i].is_array() || terms[i].size() != 3)
                throw std::invalid_argument("Expected nine RGB coefficients: " + id);
            binding->diffuse[i] = terms[i].get<std::array<float, 3>>();
            for (float value : binding->diffuse[i])
                if (!std::isfinite(value)) throw std::invalid_argument("Non-finite studio light: " + id);
        }
        light.radiance = std::move(binding);
        entries_.push_back(std::move(light));
    }
}

const StudioLightLibrary& StudioLightLibrary::installed() {
    static const StudioLightLibrary library(ResourceLocator{}.publicAsset("studiolights/world/catalog.json"));
    return library;
}

const StudioLight& StudioLightLibrary::require(const std::string& id) const {
    const auto found = std::find_if(entries_.begin(), entries_.end(),
                                    [&](const auto& light) { return light.id == id; });
    if (found == entries_.end()) throw std::invalid_argument("Unknown studio light: " + id);
    return *found;
}

void StudioLightLibrary::resolve(WorldEnvironment& world) const {
    const auto& light = require(world.studioLight);
    const auto image = std::filesystem::u8path(light.radiance->path);
    if (!std::filesystem::is_regular_file(image) || std::filesystem::file_size(image) != light.bytes)
        throw std::runtime_error("Missing or incomplete studio light: " + image.u8string());
    world.radiance = light.radiance;
}

void resolveStudioLight(WorldEnvironment& world) {
    if (world.selected()) StudioLightLibrary::installed().resolve(world);
    else world.radiance.reset();
}

} // namespace azurerender

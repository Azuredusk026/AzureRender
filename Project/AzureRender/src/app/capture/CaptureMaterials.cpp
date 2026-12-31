#include "app/capture/CaptureMaterials.hpp"

#include "assets/AssetFingerprint.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/ToonEmissionTrack.hpp"

#include <nlohmann/json.hpp>
#include <sstream>
#include <vector>

namespace azurerender::capture {
namespace {
using Json = nlohmann::json;

Json toonDetails(const AssetMaterial& m) {
    const auto& t = *m.stylizedToon;
    // Read the same packed rows as the GPU. The named fields are source values
    // for comparison with the material asset, before color conversion.
    const auto surface = packMaterialSurfaceProfile(m);
    Json result{
        {"schemaVersion", 1},
        {"surfaceLayout", PackedMaterialSurfaceProfile::kLayoutVersion},
        {"surfaceFingerprint", AssetFingerprint::of(Json(surface.rows).dump())},
        {"lightingWord", t.lightingWord()},
        {"shadowColor", t.shadow.color}, {"shadow2ndColor", t.shadow2nd.color},
        {"shadow3rdColor", t.shadow3rd.color}, {"shadowBorder", t.shadow.border},
        {"shadowBlur", t.shadow.blur}, {"shadowStrength", t.shadowStrength},
        {"shadowReceive", t.shadow.receive}, {"shadowEnvStrength", t.shadowEnvStrength},
        {"lightMinLimit", t.lightMinLimit}, {"lightMaxLimit", t.lightMaxLimit}, {"asUnlit", t.asUnlit},
        {"rimColor", t.rimColor}, {"backlightColor", t.backlightColor},
        {"outlineColor", t.outlineColor}, {"outlineWidth", t.outlineWidth}
    };
    if (t.aaStrength) result["aaStrength"] = *t.aaStrength;
    if (t.probeAnchor) result["probeAnchor"] = *t.probeAnchor;
    for (std::size_t i = 0; i < t.textures.size(); ++i) {
        if (t.textures[i] < 0) continue;
        const auto slot = StylizedToon::firstSlot + i;
        result["textures"][StylizedToon::textureNames[i]] = {
            {"index", t.textures[i]}, {"slot", slot}, {"settings", m.textureSettings.at(slot).describe()}};
    }
    if (const auto& track = t.emissionColorTrack) {
        result["emissionColorTrack"] = {
            {"binding", track->binding() == ToonEmissionTrack::Binding::Renderer ? "renderer" : "material"},
            {"restColorLinear", track->restColor()}, {"sourceFingerprint", track->sourceFingerprint()}};
    }
    return result;
}

std::string nprDetailFields(const AssetMaterial& material) {
    if (material.angelRing) {
        const auto& p = *material.angelRing;
        return ", \"angelRing\": " + nlohmann::json{
            {"schemaVersion",1},{"strength",p.strength},{"width",p.width},
            {"elevation",p.elevation},{"anisotropy",p.anisotropy},{"color",p.color}}.dump();
    }
    if (material.softShadow) {
        const auto& p = *material.softShadow;
        return ", \"softShadow\": " + nlohmann::json{
            {"schemaVersion",1},{"strength",p.strength},{"width",p.width},
            {"threshold",p.threshold},{"occlusion",p.occlusion},{"color",p.color}}.dump();
    }
    if (material.stylizedToon) return ", \"stylizedToon\": " + toonDetails(material).dump();
    return {};
}

void appendKey(std::ostream& out, const AssetMaterial& m, const std::string& details) {
    // Preserve the exact version 4 field order and default stream precision.
    out << '|' << m.name << ':' << static_cast<std::uint32_t>(m.materialClass)
        << ':' << m.materialFeatures << ':' << m.materialProfileVersion << ':' << m.materialProfileExplicit
        << ':' << m.doubleSided << ':' << m.emissiveStrength << ':' << m.radianceScale
        << details << ':' << static_cast<unsigned>(m.displayTransform);
    for (const float parameter : m.styleParameters) out << ':' << parameter;
    for (const float parameter : m.featureParameters) out << ':' << parameter;
}

void appendEntry(std::ostream& out, const AssetMaterial& m, std::size_t index, std::size_t primitives,
                 const std::string& details) {
    if (index) out << ",\n";
    out << "    {\"index\": " << index << ", \"name\": " << Json(m.name).dump()
        << ", \"class\": " << Json(assetMaterialClassName(m.materialClass)).dump()
        << ", \"features\": " << m.materialFeatures << ", \"profileVersion\": " << m.materialProfileVersion
        << ", \"emissiveStrength\": " << m.emissiveStrength << ", \"radianceScale\": " << m.radianceScale
        << details << ", \"displayTransform\": " << Json(materialDisplayTransformName(m.displayTransform)).dump()
        << ", \"styleParameters\": [" << m.styleParameters[0] << ", " << m.styleParameters[1]
        << ", " << m.styleParameters[2] << ", " << m.styleParameters[3] << "]"
        << ", \"featureParameters\": [" << m.featureParameters[0] << ", " << m.featureParameters[1]
        << ", " << m.featureParameters[2] << ", " << m.featureParameters[3] << "]"
        << ", \"profileSource\": \"" << (m.materialProfileExplicit ? "asset-extras" : "fallback/inferred")
        << "\", \"primitiveCount\": " << primitives << "}";
}
} // namespace

CaptureMaterials CaptureMaterials::collect(const LoadedAsset* asset) {
    if (!asset || asset->materials.empty()) return {};
    std::vector<std::size_t> counts(asset->materials.size());
    for (const auto& part : asset->primitives)
        if (part.materialIndex < counts.size()) ++counts[part.materialIndex];

    bool hasToon = false;
    std::ostringstream key, entries;
    for (std::size_t index = 0; index < asset->materials.size(); ++index) {
        const auto& m = asset->materials[index];
        const auto details = nprDetailFields(m);
        hasToon |= bool(m.stylizedToon);
        appendKey(key, m, details);
        appendEntry(entries, m, index, counts[index], details);
    }
    return {key.str(), entries.str() + "\n", hasToon};
}
} // namespace azurerender::capture
